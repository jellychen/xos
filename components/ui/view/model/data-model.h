/**
 * @file data-model.h
 * @brief Track stable row identities, selection and changes to provider-backed data.
 */

#ifndef XOS_UI_VIEW_MODEL_DATA_MODEL_H
#define XOS_UI_VIEW_MODEL_DATA_MODEL_H

#include "observation.h"
#include "selection-model.h"
#if !defined(XOS_UI_DISABLE_VIEW_TREE_TABLE_VIEW)
#include "../controller/container/tree-node.h"
#endif

#include <limits>
#include <string>

namespace XOS::UI {

class CommandHistory;

/**
 * @brief UI-thread row order and selection. The application supplies cell text on demand.
 * Consecutive ascending or descending IDs use a single run regardless of length.
 */
class DataModel final : public std::enable_shared_from_this<DataModel> {
    class Order;

public:

    using ReadText = std::function<std::string(RowId, std::size_t column)>;

    /**
     * @brief Largest row count representable by the signed layout indices.
     */
    static constexpr std::size_t max_rows_ = std::numeric_limits<std::int32_t>::max();

    /**
     * @brief Description of a committed edit, including the affected range and its prior order.
     */
    struct Change {
        /**
         * @brief Selects the representation or behavior for this operation.
         */
        enum class Kind {
            /**
             * @brief Reset kind for the data model.
             */
            RESET,

            /**
             * @brief Rows were added at the reported position.
             */
            INSERT,

            /**
             * @brief Rows were removed from the reported range.
             */
            ERASE,

            /**
             * @brief Move kind for the data model.
             */
            MOVE,

            /**
             * @brief Update kind for the data model.
             */
            UPDATE,

            /**
             * @brief The selected identities changed.
             */
            SELECTION
        };

        /**
         * @brief Operation that produced this notification.
         */
        Kind kind_;

        /**
         * @brief First affected display position.
         */
        std::size_t first_;

        /**
         * @brief Number of rows represented by the order or affected range.
         */
        std::size_t count_;

        /**
         * @brief Whether observers must refresh selection feedback along with the row data.
         */
        bool selection_changed_;

        /**
         * @brief Look up a viewport anchor using the order before this edit.
         * @param index Zero-based position in the collection.
         * @return The matching row identity, or no value if unavailable.
         */
        [[nodiscard]] std::optional<RowId> PreviousId(std::size_t index) const noexcept;

    private:

        friend class DataModel;
        friend class SelectionModel;

        /**
         * @brief Initialize the change.
         * @param kind Kind.
         * @param first First entry in the range.
         * @param count Number of entries in the range.
         * @param selection Selection.
         * @param previous State before the update.
         */
        Change(
            Kind                         kind,
            std::size_t                  first,
            std::size_t                  count,
            bool                         selection,
            std::shared_ptr<const Order> previous)
            : kind_(kind),
              first_(first),
              count_(count),
              selection_changed_(selection),
              previous_(std::move(previous)) {
        }

        /**
         * @brief Prior display order used to recover viewport anchors during a change callback.
         */
        std::shared_ptr<const Order> previous_;
    };

    /**
     * @brief A request becomes stale after a newer request or a data edit, including undo.
     */
    struct Request;

    struct CellEdit;

    /**
     * @brief Validate the complete batch before committing. On failure leave all values intact.
     */
    using WriteCells = std::function<bool(std::span<const CellEdit>, std::string& error)>;

    /**
     * @brief Initialize the data model.
     * @param text Text supplied by the caller.
     * @param write Write.
     */
    DataModel(ReadText text, WriteCells write);

    /**
     * @brief Check whether the data model is editable.
     * @return True when the data model is editable.
     */
    [[nodiscard]] bool IsEditable() const noexcept {
        return static_cast<bool>(write_);
    }

    /**
     * @brief Validate and submit one batch of cell changes to the provider.
     * @param cells Cells.
     * @param error Receives diagnostic text on failure.
     * @return True if the request was accepted, including a valid no-op.
     */
    bool EditCells(std::span<const CellEdit> cells, std::string& error);

    /**
     * @brief Initialize the data model with the supplied text.
     * @param text Text supplied by the caller.
     */
    explicit DataModel(ReadText text = {});

    /**
     * @brief Prevent copying of the data model instance.
     */
    DataModel(const DataModel&) = delete;

    /**
     * @brief Disallow assignment to preserve instance identity.
     */
    DataModel& operator=(const DataModel&) = delete;

    /**
     * @brief Count the rows in the current projection.
     * @return Number of entries in the current collection.
     */
    [[nodiscard]] std::size_t Count() const noexcept;

    /**
     * @brief Read the version of the last published model state.
     * @return Revision number of the current model.
     */
    [[nodiscard]] std::uint64_t Revision() const noexcept {
        return revision_;
    }

    /**
     * @brief Resolve a logical row position to its stable identity.
     * @param index Zero-based position in the collection.
     * @return Stable identity, or no value for an out-of-range position.
     */
    [[nodiscard]] std::optional<RowId> IdAt(std::size_t index) const noexcept;

    /**
     * @brief Locate the current position of a stable row identity.
     * @param id Stable row identity, independent of display order.
     * @return Display position, or no value if the identity is absent.
     */
    [[nodiscard]] std::optional<std::size_t> IndexOf(RowId id) const noexcept;

    /**
     * @brief Ask the provider for display text at a logical row and column.
     * @param index Zero-based position in the collection.
     * @param column Zero-based column position.
     * @return Cell text supplied by the data provider.
     */
    [[nodiscard]] std::string TextAt(std::size_t index, std::size_t column = 0) const;

    /**
     * @brief Access the selection shared by views of this model.
     * @return A reference valid for the lifetime of the model.
     */
    [[nodiscard]] SelectionModel& Selection() noexcept {
        return selection_;
    }

    /**
     * @brief Access the selection shared by views of this model.
     * @return A reference valid for the lifetime of the model.
     */
    [[nodiscard]] const SelectionModel& Selection() const noexcept {
        return selection_;
    }

    /**
     * @brief Register a callback until the returned observation is released.
     * @param changed Whether the previous state changed.
     * @return A token that keeps the subscription active until released.
     */
    [[nodiscard]] Observation Observe(std::function<void(const Change&)> changed);

    /**
     * @brief A hierarchy projects enabled selections and exposes visible rows to all bound views.
     * @return True when the data model is hierarchical.
     */
    [[nodiscard]] bool IsHierarchical() const noexcept;

    /**
     * @brief Check whether the data model is row enabled.
     * @param id Stable row identity, independent of display order.
     * @return True when the data model is row enabled.
     */
    [[nodiscard]] bool IsRowEnabled(RowId id) const noexcept;

    /**
     * @brief Return an interactive visible row at or beyond the requested position.
     * @param row Zero-based row position.
     * @param forward True to search toward increasing indices.
     * @return The matching position, or no value if unavailable.
     */
    [[nodiscard]] std::optional<std::size_t> EnabledRow(std::size_t row, bool forward)
        const noexcept;
#if !defined(XOS_UI_DISABLE_VIEW_TREE_TABLE_VIEW)
    /**
     * @brief Install a preorder snapshot. Structural updates must preserve the tree via SetNodes.
     * @param nodes Nodes in traversal order.
     * @return True if the change to nodes was accepted.
     */
    bool SetNodes(std::span<const TreeNode> nodes);

    /**
     * @brief Count hierarchy entries including descendants hidden by collapsed ancestors.
     * @return The current node count.
     */
    [[nodiscard]] std::size_t GetNodeCount() const noexcept;

    /**
     * @brief Read the node.
     * @param id Stable row identity, independent of display order.
     * @return The matching value, or no value if unavailable.
     */
    [[nodiscard]] std::optional<TreeNode> GetNode(RowId id) const noexcept;

    /**
     * @brief Find the immediate parent of a hierarchy entry.
     * @param id Stable row identity, independent of display order.
     * @return The matching row identity, or no value if unavailable.
     */
    [[nodiscard]] std::optional<RowId> ParentId(RowId id) const noexcept;

    /**
     * @brief Check whether another node follows at the same level.
     * @param id Stable row identity, independent of display order.
     * @return True when another node follows at the same level.
     */
    [[nodiscard]] bool HasNextSibling(RowId id) const noexcept;

    /**
     * @brief Determine whether the node exposes child rows.
     * @param id Stable row identity, independent of display order.
     * @return True when the node exposes child rows.
     */
    [[nodiscard]] bool CanExpand(RowId id) const noexcept;

    /**
     * @brief Update the expanded.
     * @param id Stable row identity, independent of display order.
     * @param expanded Expanded for expanded.
     * @return True if the change to expanded was accepted.
     */
    bool SetExpanded(RowId id, bool expanded);

    /**
     * @brief Expand the ancestors needed to expose the requested node.
     * @param id Stable row identity, independent of display order.
     * @return True if the operation succeeds.
     */
    bool RevealNode(RowId id);

    /**
     * @brief Publish a sorted or filtered result only if the data request is still current.
     * @param request Request identifying the pending operation.
     * @param nodes Nodes in traversal order.
     * @return True if the operation succeeds.
     */
    bool ApplyNodes(const Request& request, std::span<const TreeNode> nodes);
#endif

    /**
     * @brief Replace row order with a contiguous sequence of identities.
     * @param count Number of entries in the range.
     * @param first First row identity, inclusive.
     * @return True if the request was accepted, including a valid no-op.
     */
    bool ResetRange(std::size_t count, RowId first = 0);

    /**
     * @brief Replace the projected row order with the supplied identities.
     * @param ids Stable row identities in the supplied order.
     * @return True if the request was accepted, including a valid no-op.
     */
    bool Reset(std::span<const RowId> ids);

    /**
     * @brief Insert stable row identities at a display boundary.
     * @param before Insertion boundary in the current order.
     * @param ids Stable row identities in the supplied order.
     * @return True if the request was accepted, including a valid no-op.
     */
    bool Insert(std::size_t before, std::span<const RowId> ids);

    /**
     * @brief Remove a contiguous span of rows from the model.
     * @param first First entry in the range.
     * @param count Number of entries in the range.
     * @return True if the request was accepted, including a valid no-op.
     */
    bool Erase(std::size_t first, std::size_t count = 1);

    /**
     * @brief 'before' is a gap in the original order. Count() appends.
     * @param first First entry in the range.
     * @param count Number of entries in the range.
     * @param before Insertion boundary in the current order.
     * @param history Command history for undo and redo.
     * @return True if the request was accepted, including a valid no-op.
     */
    bool Move(
        std::size_t     first,
        std::size_t     count,
        std::size_t     before,
        CommandHistory* history = nullptr);

    /**
     * @brief Mark a row range for rebinding without replacing its identities.
     * @param first First entry in the range.
     * @param count Number of entries in the range.
     * @return True if the request was accepted, including a valid no-op.
     */
    bool Refresh(std::size_t first, std::size_t count = 1);

    /**
     * @brief Capture the current data revision for a deferred provider response.
     * @return Token identifying the pending model response.
     */
    [[nodiscard]] Request BeginRequest() noexcept;

    /**
     * @brief Apply a response to the matching model request.
     * @param request Request identifying the pending operation.
     * @param ids Stable row identities in the supplied order.
     * @param text Text supplied by the caller.
     * @return True if the request was accepted, including a valid no-op.
     */
    bool Apply(const Request& request, std::span<const RowId> ids, ReadText text = {});

private:

    friend class SelectionModel;
#if !defined(XOS_UI_DISABLE_VIEW_TREE_TABLE_VIEW)
    /**
     * @brief Update the projection and publish the affected visible range.
     * @param id Stable row identity, independent of display order.
     * @param expanded Expanded.
     * @param reveal Reveal.
     * @return True if the operation succeeds.
     */
    bool ChangeDisclosure(RowId id, bool expanded, bool reveal);
#endif
    /**
     * @brief Check whether the data model can edit.
     * @return True when the model can accept changes.
     */
    bool CanEdit() const noexcept;

    /**
     * @brief Move a contiguous range while preserving stable row identities.
     * @param first First entry in the range.
     * @param count Number of entries in the range.
     * @param before Insertion boundary in the current order.
     * @param identity Identity.
     * @return True if the request was accepted, including a valid no-op.
     */
    bool MoveRows(std::size_t first, std::size_t count, std::size_t before, std::uint64_t identity);

    /**
     * @brief Publish a validated row order and its change description.
     * @param next Replacement state.
     * @param kind Kind.
     * @param first First entry in the range.
     * @param count Number of entries in the range.
     * @param force Whether to bypass the unchanged-state check.
     * @return True if the request was accepted, including a valid no-op.
     */
    bool Commit(
        std::shared_ptr<Order> next,
        Change::Kind           kind,
        std::size_t            first,
        std::size_t            count,
        bool                   force = false);

    /**
     * @brief Notify listeners of a committed model change.
     * @param change Description of the committed model change.
     */
    void Publish(Change change);

    /**
     * @brief Active projection from display positions to stable row identities.
     */
    std::shared_ptr<Order> order_;

    /**
     * @brief Provider that supplies cell text on demand.
     */
    ReadText text_;

    /**
     * @brief Optional writer that accepts edits for the requested cells.
     */
    WriteCells write_;

    /**
     * @brief Selection shared by all views attached to the model.
     */
    SelectionModel selection_;

    /**
     * @brief Observers notified after the order or selection has been committed.
     */
    Detail::Observers<const Change&> changed_;

    /**
     * @brief Version of the row projection used to reject stale requests.
     */
    std::uint64_t revision_ = 0;

    /**
     * @brief Request sequence number used to reject late replies.
     */
    std::uint64_t serial_ = 0;

    /**
     * @brief Next identity to allocate for a new order.
     */
    std::uint64_t next_identity_ = 0;

    /**
     * @brief Active read scopes that prevent reentrant structural edits.
     */
    mutable std::size_t readers_ = 0;
};

}

#include "data-request.h"

#include "cell-edit.h"

#endif  // XOS_UI_VIEW_MODEL_DATA_MODEL_H
