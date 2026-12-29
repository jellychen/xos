/**
 * @file tree-view.h
 * @brief Declares a virtual tree with indexed disclosure and recycled rows.
 */

#ifndef NXR_UI_VIEW_CONTROLLER_CONTAINER_TREE_VIEW_H
#define NXR_UI_VIEW_CONTROLLER_CONTAINER_TREE_VIEW_H

#include "tree-edit.h"
#include "tree-scroll-options.h"
#include "tree-search-options.h"
#include "../../base/element-group.h"

#include "include/core/SkImage.h"

#include <span>

namespace XOS::UI {

class ListView;
class DataModel;

namespace Detail {
class TreeModel;
class TreeSelection;
class TreeRow;
}

/**
 * @brief Displays a preorder snapshot as a scrollable, keyboard-navigable outline.
 * @details Use on the UI thread. The tree copies topology and requests labels only for
 *          realized rows, explicit searches or accessibility queries.
 */
class TreeView final : public ElementGroup {
public:

    /**
     * @brief Supplies the UTF-8 label for a node ID. Must not mutate this TreeView.
     */
    using ReadLabel = std::function<std::string(std::uint64_t)>;

    /**
     * @brief Returns a shared icon for a realized node, or null to use its default icon.
     */
    using ReadIcon = std::function<sk_sp<SkImage>(std::uint64_t)>;

    /**
     * @brief Visits a node in preorder and returns false to stop traversal.
     */
    using VisitNode = std::function<bool(const TreeNode&)>;

    /**
     * @brief Approves or rejects a proposed drag move. Must not mutate the tree.
     */
    using CanDrop = std::function<bool(std::uint64_t, std::uint64_t, TreePlacement)>;

    /**
     * @brief Optional application index implementing the same search contract as FindNext.
     */
    using SearchProvider =
        std::function<std::optional<std::uint64_t>(std::string_view, const TreeSearchOptions&)>;

    /**
     * @brief Construct an empty tree with a recycled row viewport.
     */
    TreeView();

    /**
     * @brief Disconnect callbacks from the private list.
     */
    ~TreeView() override;

    /**
     * @brief Apply visual, row height, scrolling and inherited attributes.
     * @param name Declarative property name.
     * @param value Property value.
     * @return True for a recognized valid property.
     */
    bool SetAttribute(std::string_view name, std::string_view value) override;

    /**
     * @brief Set the nominal horizontal offset between parent and child rows.
     * @param indent Nonnegative distance in logical pixels.
     * @return True when the value is valid.
     */
    bool SetIndent(float indent);

    /**
     * @brief Get the configured offset for each nesting level.
     * @return Logical pixels of indentation per level.
     */
    [[nodiscard]] float GetIndent() const noexcept;

    /**
     * @brief Install a preorder forest, validating it before replacing the current model.
     * @param nodes Contiguous snapshot. Roots have depth zero and IDs are unique.
     * @param readLabel Label reader. An empty reader displays node IDs.
     * @return True on success. The previous tree remains intact on invalid input.
     */
    bool SetNodes(std::span<const TreeNode> nodes, ReadLabel readLabel = {});

    /**
     * @brief Commit ordered insert, delete, replace and move operations atomically.
     * @param edits Borrowed operations, resolved against the preceding edits in this batch.
     * @return True when the full batch is valid and the new snapshot was installed.
     */
    bool ApplyEdits(std::span<const TreeEdit> edits);

    /**
     * @brief Insert nodes relative to a target, or append roots when no target is supplied.
     * @param nodes Preorder forest to insert.
     * @param target Optional destination node.
     * @param where Position relative to the destination.
     * @return True on successful insertion.
     */
    bool InsertNodes(
        std::span<const TreeNode>    nodes,
        std::optional<std::uint64_t> target = {},
        TreePlacement                where  = TreePlacement::INSIDE);

    /**
     * @brief Remove a node and all descendants.
     * @param id Node to remove.
     * @return True on successful removal.
     */
    bool RemoveNode(std::uint64_t id);

    /**
     * @brief Remove all descendants and retain the parent node.
     * @param id Parent node.
     * @return True when the parent exists.
     */
    bool ClearChildren(std::uint64_t id);

    /**
     * @brief Clear all nodes and selection while keeping readers and styles.
     * @return True when the empty snapshot was installed.
     */
    bool Clear();

    /**
     * @brief Enable or disable one logical row without changing its descendants.
     * @param id Node identity.
     * @param enabled Whether the row accepts interaction.
     * @return True when the node exists.
     */
    bool SetNodeEnabled(std::uint64_t id, bool enabled);

    /**
     * @brief Read the row's own enabled state.
     * @param id Node identity.
     * @return True for an enabled existing node.
     */
    [[nodiscard]] bool IsNodeEnabled(std::uint64_t id) const noexcept;

    /**
     * @brief Replace a subtree at the same sibling position.
     * @param id Node to replace.
     * @param nodes Replacement preorder forest.
     * @return True on successful replacement.
     */
    bool ReplaceNode(std::uint64_t id, std::span<const TreeNode> nodes);

    /**
     * @brief Traverse the forest or one subtree iteratively in preorder.
     * @param visit Read-only callback. Return false to end iteration early.
     * @param root Optional subtree root. Empty traverses the complete forest.
     * @param visibleOnly Skip nodes hidden by disclosure.
     * @return True for a valid traversal, including a visitor-requested stop.
     */
    bool VisitNodes(
        const VisitNode&             visit,
        std::optional<std::uint64_t> root        = {},
        bool                         visibleOnly = false);

    /**
     * @brief Install a lazy icon provider. Use RefreshNode after changing an icon in its source.
     * @param readIcon Reader called only for realized nodes, or empty for default icons.
     */
    void SetIconProvider(ReadIcon readIcon);

    /**
     * @brief Replace the shared fallback images for files and branches.
     * @param file Image for ordinary rows, or null for the built-in file outline.
     * @param folder Image for expandable rows, or null for the built-in folder outline.
     */
    void SetDefaultIcons(sk_sp<SkImage> file, sk_sp<SkImage> folder);

    /**
     * @brief Enable or disable internal pointer-driven subtree moves.
     * @param enabled Whether dragging rows may propose a move.
     */
    void SetDragEnabled(bool enabled);

    /**
     * @brief Set a read-only policy for proposed pointer drops.
     * @param filter Optional approver, called when the drop destination changes and at commit.
     */
    void SetDropFilter(CanDrop filter);

    /**
     * @brief Change a branch's disclosure, preserving nested disclosure and the viewport anchor.
     * @param id Stable ID of a branch, visible or hidden.
     * @param expanded Whether its children should be exposed when their ancestors are open.
     * @return True for a valid branch.
     */
    bool SetExpanded(std::uint64_t id, bool expanded);

    /**
     * @brief Check a branch's current disclosure state.
     * @param id Node ID.
     * @return True for an expanded branch.
     */
    [[nodiscard]] bool IsExpanded(std::uint64_t id) const noexcept;

    /**
     * @brief Enable independent and range selection. The default is single selection.
     * @param enabled Whether multiple items can be selected.
     */
    void SetMultiSelect(bool enabled);

    /**
     * @brief Share visible selection by stable ID without replacing this tree's hierarchy.
     * @param data Data supplied by the caller.
     * @return True if the operation succeeds.
     */
    bool BindSelection(std::shared_ptr<DataModel> data);

    /**
     * @brief Check whether the tree accepts multiple selected rows.
     * @return True in multiple selection mode.
     */
    [[nodiscard]] bool IsMultiSelect() const noexcept;

    /**
     * @brief Replace the selected set using enabled, visible stable IDs.
     * @param ids Node IDs. The last ID becomes primary. Duplicates are allowed.
     * @return True when the full set was accepted.
     */
    bool SetSelectedNodes(std::span<const std::uint64_t> ids);

    /**
     * @brief Replace the selected set with a contiguous visible range.
     * @param first Stable ID of its anchor.
     * @param last Stable ID of the active endpoint.
     * @return True when accepted in multiple selection mode.
     */
    bool SelectRange(std::uint64_t first, std::uint64_t last);

    /**
     * @brief Add or remove an enabled, visible node without disturbing others.
     * @param id Stable ID to toggle.
     * @return True when accepted in multiple selection mode.
     */
    bool ToggleSelection(std::uint64_t id);

    /**
     * @brief Check whether an enabled, visible node belongs to the selection.
     * @param id Stable ID to query.
     * @return True if selected.
     */
    [[nodiscard]] bool IsNodeSelected(std::uint64_t id) const noexcept;

    /**
     * @brief Count selected nodes without enumerating the selected set.
     * @return Current selection size.
     */
    [[nodiscard]] std::size_t GetSelectedCount() const noexcept;

    /**
     * @brief Enumerate selected IDs in display order on the UI thread.
     * @param visit Read-only callback returning false to stop.
     * @return True if iteration was accepted.
     */
    bool VisitSelection(const std::function<bool(std::uint64_t)>& visit);

    /**
     * @brief Replace the selected set with one row or clear it.
     * @param id Visible node ID, or no value to clear selection.
     * @return True if accepted.
     */
    bool Select(std::optional<std::uint64_t> id);

    /**
     * @brief Get the primary selected visible node.
     * @return Selected ID, or no value.
     */
    [[nodiscard]] std::optional<std::uint64_t> GetSelection() const noexcept;

    /**
     * @brief Find a matching UTF-8 label without changing disclosure or selection.
     * @param query Nonempty substring to match.
     * @param options Start position, scope and matching options.
     * @return Stable matching node ID, or no value.
     */
    [[nodiscard]] std::optional<std::uint64_t> FindNext(
        std::string_view         query,
        const TreeSearchOptions& options = {});

    /**
     * @brief Install an optional read-only search provider for indexed application data.
     * @param provider Search callback, or empty to use the tree's label scan.
     */
    void SetSearchProvider(SearchProvider provider);

    /**
     * @brief Find, reveal and select a matching node, emitting the result.
     * @param query Nonempty text to search for.
     * @param search Search options.
     * @param scroll Destination alignment and animation settings.
     * @return Stable matching ID, or no value.
     */
    [[nodiscard]] std::optional<std::uint64_t> SearchAndReveal(
        std::string_view         query,
        const TreeSearchOptions& search = {},
        TreeScrollOptions        scroll = {.duration_ = std::chrono::milliseconds{220}});

    /**
     * @brief Bring a disclosed node into the viewport.
     * @param id Node ID in the visible projection.
     * @param options Alignment and animation duration.
     * @return True when the node can be positioned.
     */
    bool ScrollToNode(std::uint64_t id, TreeScrollOptions options = {});

    /**
     * @brief Open collapsed ancestors and bring the requested node into the viewport.
     * @param id Node ID, including a currently collapsed descendant.
     * @param options Alignment and animation duration.
     * @return True when the node exists.
     */
    bool EnsureNodeVisible(std::uint64_t id, TreeScrollOptions options = {});

    /**
     * @brief Check whether the node currently intersects the scroll viewport.
     * @param id Logical node to check.
     * @return True when any part of its disclosed row is in view.
     */
    [[nodiscard]] bool IsNodeInViewport(std::uint64_t id) const noexcept;

    /**
     * @brief Move to an absolute scroll offset.
     * @param offset Logical pixels from the top.
     * @param duration Native animation time, or zero for immediate positioning.
     */
    void ScrollTo(double offset, std::chrono::milliseconds duration = {});

    /**
     * @brief Stop an in-flight programmatic scroll at its displayed position.
     */
    void CancelScrollAnimation();

    /**
     * @brief Query the current programmatic scroll state.
     * @return True while an animation is active.
     */
    [[nodiscard]] bool IsScrollAnimating() const noexcept;

    /**
     * @brief Read the current position using double precision.
     * @return Logical pixel displacement.
     */
    [[nodiscard]] double GetScrollOffset() const noexcept;

    /**
     * @brief Re-read a changed label if its node has an instantiated row.
     * @param id Node to refresh.
     * @return True for existing nodes, including hidden ones.
     */
    bool RefreshNode(std::uint64_t id);

    /**
     * @brief Count all logical entries.
     * @return Snapshot size, including collapsed descendants.
     */
    [[nodiscard]] std::size_t GetNodeCount() const noexcept;

    /**
     * @brief Count rows after applying disclosure.
     * @return Number of logical rows, including those outside the viewport.
     */
    [[nodiscard]] std::size_t GetVisibleCount() const noexcept;

    /**
     * @brief Count instantiated visible and overscan rows.
     * @return Number of currently attached row views.
     */
    [[nodiscard]] std::size_t GetRealizedCount() const noexcept;

    /**
     * @brief Pick the logical row under a point for menus and custom pointer interactions.
     * @param point Coordinates local to the tree, in logical pixels.
     * @return Stable row ID, or no value outside the viewport.
     */
    [[nodiscard]] std::optional<std::uint64_t> PickNode(SkPoint point) const noexcept;

    /**
     * @brief Look up a row in the logical visible projection.
     * @param row Zero-based visible position.
     * @return Node ID or no value outside the projection.
     */
    [[nodiscard]] std::optional<std::uint64_t> GetVisibleNode(std::size_t row) const noexcept;

    /**
     * @brief Find a node in the visible projection.
     * @param id Stable application ID.
     * @return Visible row position, or no value when hidden or absent.
     */
    [[nodiscard]] std::optional<std::size_t> GetVisibleIndex(std::uint64_t id) const noexcept;

private:

    friend class Detail::TreeRow;
    struct SelectionBinding;

    /**
     * @brief Shared binding retained while the tree view needs it.
     */
    std::shared_ptr<SelectionBinding> binding_;

    /**
     * @brief Project the model selection onto visible tree rows.
     */
    void PullSelection();

    /**
     * @brief Reconcile visible rows after hierarchy changes.
     * @param previous State before the update.
     * @param changed Whether the previous state changed.
     */
    void SyncProjection(std::optional<std::uint64_t> previous, bool changed);

    /**
     * @brief Publish the tree selection back to the model.
     */
    void PushSelection();

    /**
     * @brief Tracks transient pointer state without modifying the model.
     */
    struct DragState {
        /**
         * @brief Captured source node for the gesture.
         */
        std::optional<std::uint64_t> source_;

        /**
         * @brief Current accepted drop target.
         */
        std::optional<std::uint64_t> target_;

        /**
         * @brief Press location in tree coordinates.
         */
        SkPoint origin_{};

        /**
         * @brief Latest pointer location in tree coordinates.
         */
        SkPoint point_{};

        /**
         * @brief Drop placement shown on the target row.
         */
        TreePlacement placement_ = TreePlacement::INSIDE;

        /**
         * @brief Whether movement has crossed the drag threshold.
         */
        bool active_ = false;

        /**
         * @brief Whether the press held Shift.
         */
        bool extend_selection_ = false;

        /**
         * @brief Whether the press held Control or Command.
         */
        bool toggle_selection_ = false;

        /**
         * @brief Last native autoscroll sample.
         */
        Window::Clock::time_point tick_{};
    };

    /**
     * @brief Protect the internal viewport against externally inserted children.
     * @param index Requested insertion position.
     * @param child Requested child.
     * @return False. Data must be supplied through SetNodes.
     */
    bool InsertChild(std::size_t index, std::shared_ptr<Element> child) override;

    /**
     * @brief Keep the internal viewport attached for the tree's lifetime.
     * @param child Child requested for removal.
     * @return Empty.
     */
    std::shared_ptr<Element> RemoveChild(const Element& child) override;

    /**
     * @brief Handle portable navigation and activation commands.
     * @param event Text command routed to the focused tree.
     * @return True when handled.
     */
    bool OnTextInput(const TextInputEvent& event) override;

    /**
     * @brief Capture pointer input at the tree so recycling a row cannot interrupt a drag.
     * @param event Tree-local pointer input.
     * @return True while the gesture is handled by this tree.
     */
    bool OnPointer(const PointerEvent& event) override;

    /**
     * @brief Target the pointed row while retaining an existing selection of that row.
     * @param point Tree-local pointer location.
     * @return True when a row context menu was dispatched.
     */
    bool OnContextMenu(SkPoint point) override;

    /**
     * @brief Commit a single or grouped subtree move as one batch.
     * @param source Row the drag started on.
     * @param target Stable destination ID.
     * @param where Insertion position relative to the destination.
     */
    void DropSelection(std::uint64_t source, std::uint64_t target, TreePlacement where);

    /**
     * @brief Advance edge autoscroll during a native paint frame.
     * @param stamp Native monotonic frame time.
     * @return True while an active drag can scroll at the edge.
     */
    bool OnFrame(Window::Clock::time_point stamp) override;

    /**
     * @brief Update the selected row when focus enters or leaves the outline.
     * @param focused Whether the outline gained focus.
     */
    void OnFocusChanged(bool focused) override;

    /**
     * @brief Get a label through the read-only model callback.
     * @param id Node to describe.
     * @return UTF-8 display label.
     */
    [[nodiscard]] std::string Describe(std::uint64_t id);

    /**
     * @brief Ask for an icon only when realizing or explicitly refreshing a row.
     * @param id Node ID.
     * @param branch Whether the row represents an expandable node.
     * @return Shared image, possibly empty.
     */
    [[nodiscard]] sk_sp<SkImage> GetIcon(std::uint64_t id, bool branch);

    /**
     * @brief Compute the disclosure slot while leaving room for icons and text.
     * @param depth Logical nesting level.
     * @param width Actual row width in logical pixels.
     * @return Left edge of the disclosure slot.
     */
    [[nodiscard]] float GetDisclosureLeft(std::uint32_t depth, float width) const noexcept;

    /**
     * @brief Update the prospective drop target without changing any tree links.
     * @param point Tree-local pointer position.
     * @param refreshFilter True to recheck the drop policy before releasing the pointer.
     */
    void UpdateDrag(SkPoint point, bool refreshFilter = false);

    /**
     * @brief Clear transient drag state and invalidate its previous indicator.
     */
    void CancelDrag();

    /**
     * @brief Look up the edge's scroll velocity in logical pixels per second.
     * @return Signed rate, or zero outside the active margins.
     */
    [[nodiscard]] double GetDragScrollSpeed() const noexcept;

    /**
     * @brief Schedule redraw of one realized row without re-reading any data.
     * @param id Logical row identity, or no value.
     */
    void RedrawRow(std::optional<std::uint64_t> id);

    /**
     * @brief Resolve the selected or leading visible row for keyboard focus feedback.
     * @return Focus indicator's node, if the viewport has any rows.
     */
    [[nodiscard]] std::optional<std::uint64_t> GetFocusNode() const noexcept;

    /**
     * @brief Refresh styles in the existing row pool.
     */
    void RefreshPresentation();

    /**
     * @brief Repaint the realized selection styles without rebinding their contents.
     */
    void RedrawSelection();

    /**
     * @brief Resolve the first selected stable ID.
     * @return First selected ID or no value.
     */
    [[nodiscard]] std::optional<std::uint64_t> GetFirstSelectedNode() const noexcept;

    /**
     * @brief Keep the primary, focus and range anchor valid after a projection edit.
     */
    void ReconcileSelection();

    /**
     * @brief Report primary and membership changes without enumerating selected rows.
     * @param previous Primary selection before the update.
     * @param membershipChanged Whether selected membership changed.
     */
    void NotifySelection(std::optional<std::uint64_t> previous, bool membershipChanged);

    /**
     * @brief Select and activate an accessible logical row.
     * @param row Visible row index.
     */
    void ActivateRow(std::size_t row);

    /**
     * @brief Internal scroll viewport and row pool.
     */
    std::shared_ptr<ListView> list_;

    /**
     * @brief Current logical projection and disclosure state.
     */
    std::unique_ptr<Detail::TreeModel> model_;

    /**
     * @brief Read-only text provider.
     */
    ReadLabel read_label_;

    /**
     * @brief Optional on-demand row icon reader.
     */
    ReadIcon read_icon_;

    /**
     * @brief Optional application index for label search.
     */
    SearchProvider search_provider_;

    /**
     * @brief Current animation driving the list's pixel offset, or zero when idle.
     */
    AnimationId scroll_animation_ = 0;

    /**
     * @brief Revision for synchronous scroll callbacks that request another destination.
     */
    std::uint64_t scroll_revision_ = 0;

    /**
     * @brief Shared default for rows with no children.
     */
    sk_sp<SkImage> file_icon_;

    /**
     * @brief Shared default for expandable rows.
     */
    sk_sp<SkImage> folder_icon_;

    /**
     * @brief Client policy for pointer-driven subtree moves.
     */
    CanDrop can_drop_;

    /**
     * @brief Current gesture and insertion indicator.
     */
    DragState drag_;

    /**
     * @brief Selected visible node ID, independent of recycled rows.
     */
    std::optional<std::uint64_t> selection_;

    /**
     * @brief Compressed preorder intervals for the selected set.
     */
    std::unique_ptr<Detail::TreeSelection> selected_;

    /**
     * @brief Keyboard and pointer navigation target, which need not remain selected.
     */
    std::optional<std::uint64_t> focused_node_;

    /**
     * @brief Fixed stable anchor used by consecutive Shift selections.
     */
    std::optional<std::uint64_t> selection_anchor_;

    /**
     * @brief Whether the tree accepts multiple selected rows.
     */
    bool multi_select_ = false;

    /**
     * @brief Row height in logical pixels.
     */
    float row_height_ = 22;

    /**
     * @brief Horizontal indentation per nesting level.
     */
    float indent_ = 14;

    /**
     * @brief Label font size in logical pixels.
     */
    float font_size_ = 13;

    /**
     * @brief Normal text and disclosure icon color.
     */
    SkColor text_color_ = SkColorSetRGB(32, 38, 46);

    /**
     * @brief Text and icon color for a disabled row.
     */
    SkColor disabled_row_color_ = SkColorSetRGB(105, 112, 120);

    /**
     * @brief Fill behind a pointed, unselected row.
     */
    SkColor hover_color_ = SkColorSetARGB(18, 100, 110, 128);

    /**
     * @brief Fill behind the selected row.
     */
    SkColor selection_color_ = SkColorSetARGB(48, 63, 124, 219);

    /**
     * @brief Focus ring and insertion indicator color.
     */
    SkColor focus_color_ = SkColorSetRGB(57, 104, 161);

    /**
     * @brief Whether the caller enabled pointer-driven subtree moves.
     */
    bool drag_enabled_ = false;

    /**
     * @brief Whether rows show their default or supplied icons.
     */
    bool show_icons_ = true;

    /**
     * @brief Whether an application reader or filter is on the stack.
     */
    bool reading_model_ = false;
};

}

#endif
