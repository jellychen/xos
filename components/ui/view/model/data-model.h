#pragma once

#include "observation.h"
#include "selection-model.h"
#if !defined(XOS_UI_DISABLE_VIEW_TREE_TABLE_VIEW)
#include "view/controller/container/tree-node.h"
#endif

#include <limits>
#include <string>

namespace XOS::UI {

class CommandHistory;

/**
 * UI-thread row order and selection. The application supplies cell text on demand.
 * Consecutive ascending or descending IDs use a single run regardless of length.
 */
class DataModel final : public std::enable_shared_from_this<DataModel> {
    struct Order;

public:

    using ReadText                       = std::function<std::string(RowId, std::size_t column)>;
    static constexpr std::size_t MaxRows = std::numeric_limits<std::int32_t>::max();

    struct Change {
        enum class Kind {
            RESET,
            INSERT,
            ERASE,
            MOVE,
            UPDATE,
            SELECTION
        };
        Kind        kind_;
        std::size_t first_, count_;
        bool        selection_changed_;
        /** Look up a viewport anchor using the order before this edit. */
        [[nodiscard]] std::optional<RowId> PreviousId(std::size_t index) const noexcept;

    private:

        friend class DataModel;
        friend class SelectionModel;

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

        std::shared_ptr<const Order> previous_;
    };

    /** A request becomes stale after a newer request or a data edit, including undo. */
    struct Request {
    private:

        friend class DataModel;
        std::weak_ptr<const Order> order_;
        std::uint64_t              serial_ = 0;
    };

    struct CellEdit {
        RowId       id_;
        std::size_t column_;
        std::string value_;
    };

    /** Validate the complete batch before committing. On failure leave all values intact. */
    using WriteCells = std::function<bool(std::span<const CellEdit>, std::string& error)>;
    DataModel(ReadText text, WriteCells write);

    [[nodiscard]] bool IsEditable() const noexcept {
        return static_cast<bool>(write_);
    }

    bool EditCells(std::span<const CellEdit> cells, std::string& error);

    explicit DataModel(ReadText text = {});
    DataModel(const DataModel&)                           = delete;
    DataModel&                operator=(const DataModel&) = delete;
    [[nodiscard]] std::size_t Count() const noexcept;

    [[nodiscard]] std::uint64_t Revision() const noexcept {
        return revision_;
    }

    [[nodiscard]] std::optional<RowId>       IdAt(std::size_t index) const noexcept;
    [[nodiscard]] std::optional<std::size_t> IndexOf(RowId id) const noexcept;
    [[nodiscard]] std::string TextAt(std::size_t index, std::size_t column = 0) const;

    [[nodiscard]] SelectionModel& Selection() noexcept {
        return selection_;
    }

    [[nodiscard]] const SelectionModel& Selection() const noexcept {
        return selection_;
    }

    [[nodiscard]] Observation Observe(std::function<void(const Change&)> changed);

    /** A hierarchy projects enabled selections and exposes visible rows to all bound views. */
    [[nodiscard]] bool IsHierarchical() const noexcept;
    [[nodiscard]] bool IsRowEnabled(RowId id) const noexcept;
    /** Return an interactive visible row at or beyond the requested position. */
    [[nodiscard]] std::optional<std::size_t> EnabledRow(std::size_t row, bool forward)
        const noexcept;
#if !defined(XOS_UI_DISABLE_VIEW_TREE_TABLE_VIEW)
    /** Install a preorder snapshot. Structural updates must preserve the tree via SetNodes. */
    bool                                  SetNodes(std::span<const TreeNode> nodes);
    [[nodiscard]] std::size_t             GetNodeCount() const noexcept;
    [[nodiscard]] std::optional<TreeNode> GetNode(RowId id) const noexcept;
    [[nodiscard]] std::optional<RowId>    ParentId(RowId id) const noexcept;
    [[nodiscard]] bool                    HasNextSibling(RowId id) const noexcept;
    [[nodiscard]] bool                    CanExpand(RowId id) const noexcept;
    bool                                  SetExpanded(RowId id, bool expanded);
    bool                                  RevealNode(RowId id);
    /** Publish a sorted or filtered result only if the data request is still current. */
    bool ApplyNodes(const Request& request, std::span<const TreeNode> nodes);
#endif

    bool ResetRange(std::size_t count, RowId first = 0);
    bool Reset(std::span<const RowId> ids);
    bool Insert(std::size_t before, std::span<const RowId> ids);
    bool Erase(std::size_t first, std::size_t count = 1);
    /** 'before' is a gap in the original order. Count() appends. */
    bool Move(
        std::size_t     first,
        std::size_t     count,
        std::size_t     before,
        CommandHistory* history = nullptr);
    bool                  Refresh(std::size_t first, std::size_t count = 1);
    [[nodiscard]] Request BeginRequest() noexcept;
    bool Apply(const Request& request, std::span<const RowId> ids, ReadText text = {});

private:

    friend class SelectionModel;
#if !defined(XOS_UI_DISABLE_VIEW_TREE_TABLE_VIEW)
    bool ChangeDisclosure(RowId id, bool expanded, bool reveal);
#endif
    bool CanEdit() const noexcept;
    bool MoveRows(std::size_t first, std::size_t count, std::size_t before, std::uint64_t identity);
    bool Commit(
        std::shared_ptr<Order> next,
        Change::Kind           kind,
        std::size_t            first,
        std::size_t            count,
        bool                   force = false);
    void                             Publish(Change change);
    std::shared_ptr<Order>           order_;
    ReadText                         text_;
    WriteCells                       write_;
    SelectionModel                   selection_;
    Detail::Observers<const Change&> changed_;
    std::uint64_t                    revision_ = 0, serial_ = 0;
    std::uint64_t                    next_identity_ = 0;
    mutable std::size_t              readers_       = 0;
};

}
