/**
 * @file tree-view.cc
 * @brief Implements the recyclable Skia outline, disclosure, selection and keyboard navigation.
 */

#include "tree-view.h"

#include "list-view.h"
#include "tree-model.h"
#include "../../model/data-model.h"
#include "tree-selection.h"
#include "tree-transaction.h"
#include "../../attr/attributes.h"
#include "common/functional/scope-exit.h"
#include "../../../renderer/image-asset.h"
#include "../../../renderer/text/text-layout.h"
#include "../basic/label.h"

#include "include/core/SkCanvas.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPathBuilder.h"
#include "include/core/SkSamplingOptions.h"
#include "include/core/SkString.h"
#include "modules/skunicode/include/SkUnicode.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace XOS::UI {
/**
 * @brief Keeps tree selection and model identities synchronized during changes.
 */
struct TreeView::SelectionBinding {
    /**
     * @brief Shared data retained while the tree view needs it.
     */
    std::shared_ptr<DataModel> data_;

    /**
     * @brief Subscription to changes in the underlying hierarchy.
     */
    Observation changes_;

    /**
     * @brief Guards against recursive propagation between selection models.
     */
    bool syncing_ = false;

    /**
     * @brief Whether a visible row projection is being rebuilt.
     */
    bool projecting_ = false;

    /**
     * @brief Whether the selected identity set needs to be synchronized.
     */
    bool membership_changed_ = false;
};

/**
 * @brief Share visible selection by stable ID without replacing this tree's hierarchy.
 * @param data Data supplied by the caller.
 * @return True if the operation succeeds.
 */
bool TreeView::BindSelection(std::shared_ptr<DataModel> data) {
    if (reading_model_) {
        return false;
    }
    if (!data) {
        binding_.reset();
        return true;
    }
    if (weak_from_this().expired()) {
        return false;
    }
    if (binding_ && binding_->data_ == data) {
        return true;
    }
    const auto weak = std::weak_ptr(std::static_pointer_cast<TreeView>(shared_from_this()));
    auto       link = std::make_shared<SelectionBinding>();
    link->data_     = std::move(data);
    link->changes_  = link->data_->Observe([weak](const DataModel::Change& change) {
        if (change.selection_changed_) {
            if (auto tree = weak.lock()) {
                tree->PullSelection();
            }
        }
    });
    binding_        = std::move(link);
    PullSelection();
    return true;
}

/**
 * @brief Project the model selection onto visible tree rows.
 */
void TreeView::PullSelection() {
    const auto link = binding_;
    if (!link || link->syncing_ || reading_model_ || !model_) {
        return;
    }
    link->syncing_ = true;
    const Common::ScopeExit finish([&]() noexcept { link->syncing_ = false; });
    const auto&             selection = link->data_->Selection();
    auto                    current   = selection.Current();
    if (current && (!GetVisibleIndex(*current) || !IsNodeEnabled(*current))) {
        current.reset();
    }
    if (!multi_select_ || selection.Count() <= 1) {
        if (selection_ != current || GetSelectedCount() > 1) {
            Select(current);
        }
        return;
    }
    if (!link->data_->IsHierarchical() && model_->HasConsecutiveIds() && model_->Size()) {
        const auto base = model_->Get(0).id_;
        const auto last = model_->Get(static_cast<std::uint32_t>(model_->Size() - 1)).id_;
        Detail::TreeSelection::Intervals spans;
        std::size_t                      count = 0;
        for (const auto& range : selection.selected_) {
            if (range.high_ < base) {
                continue;
            }
            if (range.low_ > last) {
                break;
            }
            const auto start = static_cast<std::uint32_t>(std::max(base, range.low_) - base);
            const auto end   = static_cast<std::uint32_t>(std::min(last, range.high_) - base + 1);
            const auto visible =
                model_->CountEnabledBefore(end) - model_->CountEnabledBefore(start);
            if (!visible) {
                continue;
            }
            spans.emplace_hint(spans.end(), start, end);
            count += visible;
        }
        const auto previous = selection_;
        const bool changed  = selected_->SetIntervals(std::move(spans), count);
        selection_ = focused_node_ = current ? current : GetFirstSelectedNode();
        const auto anchor          = selection.Anchor();
        selection_anchor_          = anchor && IsNodeSelected(*anchor) ? anchor : selection_;
        if (changed || previous != selection_) {
            RedrawSelection();
        }
        NotifySelection(previous, changed);
        return;
    }

    /*
     * Project the smaller set. A small outline must never enumerate a million selected rows.
     */
    std::vector<RowId> ids;
    if (selection.Count() <= GetVisibleCount()) {
        selection.Visit([&](RowId id) {
            if (id != current && GetVisibleIndex(id) && IsNodeEnabled(id)) {
                ids.push_back(id);
            }
            return true;
        });
    } else {
        for (std::size_t i = 0; i < GetVisibleCount(); ++i) {
            const auto id = *GetVisibleNode(i);
            if (id != current && selection.Contains(id) && IsNodeEnabled(id)) {
                ids.push_back(id);
            }
        }
    }
    if (current) {
        ids.push_back(*current);
    }
    SetSelectedNodes(ids);
}

/**
 * @brief Reconcile visible rows after hierarchy changes.
 * @param previous State before the update.
 * @param changed Whether the previous state changed.
 */
void TreeView::SyncProjection(std::optional<RowId> previous, bool changed) {
    const auto link = binding_;
    if (!link || link->syncing_) {
        NotifySelection(previous, changed);
        return;
    }
    link->projecting_         = true;
    link->membership_changed_ = changed;
    PullSelection();
    link->projecting_ = false;
    link->syncing_    = true;
    const Common::ScopeExit finish([&]() noexcept { link->syncing_ = false; });
    NotifySelection(previous, link->membership_changed_);
}

/**
 * @brief Publish the tree selection back to the model.
 */
void TreeView::PushSelection() {
    const auto link = binding_;
    if (!link || link->syncing_) {
        return;
    }
    link->syncing_ = true;
    const Common::ScopeExit finish([&]() noexcept { link->syncing_ = false; });
    auto&                   selection = link->data_->Selection();
    if (GetSelectedCount() <= 1) {
        if (!selection_ || !link->data_->IndexOf(*selection_)) {
            selection.Clear();
        } else {
            selection.Select(*selection_);
        }
        return;
    }
    if (model_ && model_->HasConsecutiveIds() && model_->Size() && selection_) {
        const auto base = model_->Get(0).id_;
        const auto last = model_->Get(static_cast<std::uint32_t>(model_->Size() - 1)).id_;
        if (selection.CoversDomain(base, last)) {
            /*
             * Split only spans that contain hidden or disabled nodes. A whole
             * visible subtree remains one interval regardless of its size.
             */
            SelectionModel::Ranges ranges;
            const auto             append = [&](auto&         self,
                                    std::uint32_t begin,
                                    std::uint32_t end,
                                    std::size_t   left,
                                    std::size_t   right) -> void {
                if (left == right) {
                    return;
                }
                if (right - left == end - begin) {
                    ranges.push_back({base + begin, base + (end - 1)});
                    return;
                }
                const auto mid   = begin + (end - begin) / 2;
                const auto count = model_->CountEnabledBefore(mid);
                self(self, begin, mid, left, count);
                self(self, mid, end, count, right);
            };
            for (const auto& [start, end] : selected_->GetIntervals()) {
                append(
                    append,
                    start,
                    end,
                    model_->CountEnabledBefore(start),
                    model_->CountEnabledBefore(end));
            }
            const auto anchor = selection_anchor_ && IsNodeSelected(*selection_anchor_)
                                    ? selection_anchor_
                                    : selection_;
            selection.Replace(std::move(ranges), selection_, anchor);
            return;
        }
    }
    std::vector<RowId> ids;
    ids.reserve(GetSelectedCount());
    VisitSelection([&](RowId id) {
        if (id != selection_ && link->data_->IndexOf(id)) {
            ids.push_back(id);
        }
        return true;
    });
    if (selection_ && link->data_->IndexOf(*selection_)) {
        ids.push_back(*selection_);
    }
    selection.Set(ids);
}

namespace {

constexpr char kRowHeight[]         = "row-height";
constexpr char kIndent[]            = "indent";
constexpr char kFontSize[]          = "font-size";
constexpr char kRowTextColor[]      = "row-text-color";
constexpr char kRowDisabledColor[]  = "row-disabled-text-color";
constexpr char kRowHoverColor[]     = "row-hover-color";
constexpr char kRowSelectionColor[] = "row-selection-color";
constexpr char kRowFocusColor[]     = "row-focus-color";
constexpr char kMultiSelect[]       = "multi-select";
constexpr char kDraggable[]         = "drag-enabled";
constexpr char kShowIcons[]         = "show-icons";
constexpr char kFileIcon[]          = "file-icon-src";
constexpr char kFolderIcon[]        = "folder-icon-src";
constexpr char kScrollbarPrefix[]   = "scrollbar-";
constexpr char kShowScrollbar[]     = "scrollbar";
constexpr char kSmoothScrolling[]   = "smooth-scrolling";

constexpr char kNodeExpanded[]        = "node-expanded";
constexpr char kNodeCollapsed[]       = "node-collapsed";
constexpr char kNodeActivated[]       = "node-activated";
constexpr char kSelectionChanged[]    = "selection-changed";
constexpr char kSelectionSetChanged[] = "selection-set-changed";
constexpr char kNodesMoved[]          = "nodes-moved";
constexpr char kNodeContextMenu[]     = "node-context-menu";
constexpr char kNodeMoved[]           = "node-moved";
constexpr char kNodeRevealed[]        = "node-revealed";
constexpr char kNodeFound[]           = "node-found";
constexpr char kNodesChanged[]        = "nodes-changed";
constexpr char kNodeEnabled[]         = "node-enabled";
constexpr char kNodeDisabled[]        = "node-disabled";
constexpr char kSearchMiss[]          = "search-miss";
constexpr char kScrollStarted[]       = "scroll-animation-started";
constexpr char kScrollFinished[]      = "scroll-animation-finished";
constexpr char kScrollCancelled[]     = "scroll-animation-cancelled";
constexpr char kPointerDown[]         = "pointer-down";
constexpr char kPointerScroll[]       = "scroll";
constexpr char kNeutralLocale[]       = "und";
constexpr char kBefore[]              = "before";
constexpr char kInside[]              = "inside";
constexpr char kAfter[]               = "after";
constexpr char kMoveSeparator[]       = " ";

constexpr float  kInset             = 6;
constexpr float  kDisclosureWidth   = 16;
constexpr float  kMinimumLabelWidth = 32;
constexpr float  kIconWidth         = 16;
constexpr float  kDragThreshold     = 4;
constexpr float  kDropEdge          = .28f;
constexpr float  kScrollMargin      = 28;
constexpr double kMaxDragScroll     = 820;

/**
 * @brief Detect labels that can use allocation-free ASCII case matching.
 * @param text Borrowed UTF-8 label.
 * @return True for all-ASCII input.
 */
bool IsAscii(std::string_view text) noexcept {
    return std::ranges::all_of(text, [](unsigned char value) { return value < 128; });
}

/**
 * @brief Fold an ASCII letter without changing multibyte UTF-8 bytes.
 * @param value Input byte.
 * @return Uppercased ASCII byte or original byte.
 */
char UpperAscii(char value) noexcept {
    return value >= 'a' && value <= 'z' ? static_cast<char>(value - 'a' + 'A') : value;
}

/**
 * @brief Normalize a Unicode search term or label using the shared ICU backend.
 * @param value Borrowed UTF-8 text.
 * @return Uppercased text in locale-independent form.
 */
SkString UpperText(std::string_view value) {
    const auto     unicode = Detail::GetTextUnicode();
    const SkString text(value.data(), value.size());
    return unicode ? unicode->toUpper(text, kNeutralLocale) : text;
}

}

namespace Detail {

/**
 * @brief A viewport-owned recyclable row with a shaped label and a Skia disclosure chevron.
 */
class TreeRow final : public Label {
public:

    /**
     * @brief Configure a recyclable single-line row.
     */
    TreeRow() {
        SetTextEllipsis(true);
    }

    /**
     * @brief Rebind this row's content and appearance.
     * @param tree Owning outline.
     * @param index Preorder node index.
     */
    void Bind(TreeView& tree, std::uint32_t index) {
        const auto node = tree.model_->Get(index);
        index_          = index;
        id_             = node.id_;
        depth_          = node.depth_;
        branch_         = tree.model_->CanExpand(index);
        expanded_       = node.expanded_;
        SetText(tree.Describe(id_));
        icon_ = tree.GetIcon(id_, branch_);
        SetTextColor(node.enabled_ ? tree.text_color_ : tree.disabled_row_color_);
        SetEnabled(node.enabled_);
        static_cast<void>(SetFontSize(tree.font_size_));
    }

private:

    /**
     * @brief Find the current outline through the attached row viewport.
     * @return Borrowed owner or null when detached.
     */
    [[nodiscard]] TreeView* Owner() const noexcept {
        const auto parent = dynamic_cast<ListView*>(GetParent());
        return parent ? dynamic_cast<TreeView*>(parent->GetParent()) : nullptr;
    }

    /**
     * @brief Draw selection and disclosure with shaped text.
     * @param canvas Borrowed Skia canvas.
     * @param bounds Local row bounds.
     */
    void OnDraw(SkCanvas& canvas, const SkRect& bounds) override {
        const auto tree = Owner();
        if (!tree) {
            return;
        }
        SkPaint paint;
        paint.setAntiAlias(true);
        const bool selected   = IsEnabled() && tree->selected_->Contains(index_);
        const bool hovered    = GetState() == ElementState::HOVER;
        const bool dropTarget = tree->drag_.active_ && tree->drag_.target_ == id_;
        const bool insertInto = dropTarget && tree->drag_.placement_ == TreePlacement::INSIDE;
        const auto highlight  = bounds.makeInset(2, 1);
        if (!highlight.isEmpty() && (selected || hovered || insertInto)) {
            paint.setColor(selected || insertInto ? tree->selection_color_ : tree->hover_color_);
            canvas.drawRoundRect(highlight, 3, 3, paint);
        }
        const bool focused = tree->GetStates().Has(ElementState::FOCUS) &&
                             tree->HasActiveWindow() && tree->GetFocusNode() == id_;
        if (!highlight.isEmpty() && (focused || insertInto)) {
            paint.setColor(tree->focus_color_);
            paint.setStyle(SkPaint::kStroke_Style);
            paint.setStrokeWidth(0);
            canvas.drawRoundRect(highlight, 3, 3, paint);
        }

        const auto left   = tree->GetDisclosureLeft(depth_, bounds.width());
        const auto middle = bounds.centerY();
        paint.setColor(IsEnabled() ? tree->text_color_ : tree->disabled_row_color_);
        paint.setStyle(SkPaint::kStroke_Style);
        paint.setStrokeWidth(1.15f);
        paint.setStrokeCap(SkPaint::kRound_Cap);
        paint.setStrokeJoin(SkPaint::kRound_Join);
        if (branch_) {
            const auto        x    = left + kDisclosureWidth * .5f;
            static const auto open = SkPath::Polygon(
                {
                    {-3, -1.5f},
                    { 0,  1.5f},
                    { 3, -1.5f}
            },
                false);
            static const auto closed = SkPath::Polygon(
                {
                    {-1.5f, -3},
                    { 1.5f,  0},
                    {-1.5f,  3}
            },
                false);
            SkAutoCanvasRestore restore(&canvas, true);
            canvas.translate(x, middle);
            canvas.drawPath(expanded_ ? open : closed, paint);
        }

        const auto iconLeft = left + kDisclosureWidth;
        if (tree->show_icons_) {
            DrawIcon(canvas, iconLeft, middle, paint);
        }
        if (dropTarget && !insertInto && highlight.width() > 0) {
            paint.setColor(tree->focus_color_);
            paint.setStrokeWidth(0);
            const auto edge =
                tree->drag_.placement_ == TreePlacement::BEFORE ? 1 : bounds.bottom() - 1;
            canvas.drawLine(left, edge, bounds.right() - 4, edge, paint);
        }
        const auto text = SkRect::MakeLTRB(
            iconLeft + (tree->show_icons_ ? kIconWidth + 3 : 0),
            0,
            bounds.right() - kInset,
            bounds.bottom());
        if (!text.isEmpty()) {
            DrawText(canvas, text, false);
        }
    }

    /**
     * @brief Paint a custom image or the default folder/file outline.
     * @param canvas Borrowed Skia canvas.
     * @param left Left edge of the icon slot.
     * @param center Vertical center of the row.
     * @param paint Foreground stroke style.
     */
    void DrawIcon(SkCanvas& canvas, float left, float center, SkPaint& paint) const {
        if (icon_) {
            const float scale  = 13.f / std::max(icon_->width(), icon_->height());
            const float width  = icon_->width() * scale;
            const float height = icon_->height() * scale;
            canvas.drawImageRect(
                icon_,
                SkRect::MakeXYWH(
                    left + (kIconWidth - width) * .5f, center - height * .5f, width, height),
                SkSamplingOptions(SkFilterMode::kLinear));
            return;
        }
        static const auto folder = SkPath::Polygon(
            {
                {   0, 10},
                {   0,  0},
                {   4,  0},
                {5.5f,  2},
                {  12,  2},
                {  12, 10}
        },
            true);
        static const auto file = SkPathBuilder()
                                     .moveTo(2, 10)
                                     .lineTo(2, -1)
                                     .lineTo(7, -1)
                                     .lineTo(10.5f, 2.5f)
                                     .lineTo(10.5f, 10)
                                     .close()
                                     .moveTo(7, -1)
                                     .lineTo(7, 2.5f)
                                     .lineTo(10.5f, 2.5f)
                                     .detach();
        SkAutoCanvasRestore restore(&canvas, true);
        canvas.translate(left + 2, center - 5);
        canvas.drawPath(branch_ ? folder : file, paint);
    }

    /**
     * @brief Preorder position of the currently bound node.
     */
    std::uint32_t index_ = 0;

    /**
     * @brief Stable identity of the currently bound node.
     */
    std::uint64_t id_ = 0;

    /**
     * @brief Current node depth, independent of visual indentation.
     */
    std::uint32_t depth_ = 0;

    /**
     * @brief Whether the row displays a disclosure chevron.
     */
    bool branch_ = false;

    /**
     * @brief Whether the chevron points down.
     */
    bool expanded_ = false;

    /**
     * @brief Optional application-supplied icon for the realized row.
     */
    sk_sp<SkImage> icon_;
};

}

/**
 * @brief Set up a focusable tree around a viewport-sized uniform row pool.
 */
TreeView::TreeView()
    : list_(std::make_shared<ListView>()), selected_(std::make_unique<Detail::TreeSelection>()) {
    SetFocusable(true);
    list_->EditLayout([](YGNodeRef node) {
        YGNodeStyleSetFlexGrow(node, 1);
        YGNodeStyleSetFlexShrink(node, 1);
    });
    static_cast<void>(list_->SetRowHeight(row_height_));
    ElementGroup::InsertChild(0, list_);
    for (const auto* input : {kPointerDown, kPointerScroll}) {
        AddEventListener(
            input, EventPhase::CAPTURE, [this](ViewEvent&) { CancelScrollAnimation(); });
    }
    list_->SetAccessibleRows(
        [this](std::size_t row) {
            const auto id = GetVisibleNode(row);
            return id ? Describe(*id) : std::string{};
        },
        [this](std::size_t row) { ActivateRow(row); },
        [this](std::size_t row) {
            const auto id = GetVisibleNode(row);
            return id && IsNodeEnabled(*id);
        });
}

/**
 * @brief Release row and accessibility callbacks before destroying the owner.
 */
TreeView::~TreeView() {
    list_->SetAccessibleRows({});
    static_cast<void>(list_->SetItems(0, {}, {}));
}

/**
 * @brief Apply tree styles and forward viewport attributes to the internal list.
 * @param name Property name.
 * @param value Property value.
 * @return True for a recognized valid property.
 */
bool TreeView::SetAttribute(std::string_view name, std::string_view value) {
    if (name == "accessibility-label") {
        return list_->SetAttribute(name, value);
    }
    if (reading_model_) {
        return false;
    }
    if (name == kFileIcon || name == kFolderIcon) {
        auto image = Detail::LoadRasterImage(value);
        if (!image) {
            return false;
        }
        (name == kFileIcon ? file_icon_ : folder_icon_) = std::move(image);
        RefreshPresentation();
        return true;
    }
    if (name == kShowIcons) {
        const auto enabled = Detail::ParseBoolean(value);
        if (!enabled) {
            return false;
        }
        if (show_icons_ != *enabled) {
            show_icons_ = *enabled;
            RefreshPresentation();
        }
        return true;
    }
    if (name == kMultiSelect) {
        const auto enabled = Detail::ParseBoolean(value);
        if (!enabled) {
            return false;
        }
        SetMultiSelect(*enabled);
        return true;
    }
    if (name == kDraggable) {
        const auto enabled = Detail::ParseBoolean(value);
        if (!enabled) {
            return false;
        }
        SetDragEnabled(*enabled);
        return true;
    }
    if (name == kIndent) {
        const auto indent = Detail::ParseNumber(value);
        return indent && SetIndent(*indent);
    }
    if (name == kRowHeight || name == kFontSize) {
        const auto number = Detail::ParseNumber(value);
        if (!number || !std::isfinite(*number) || *number < 1 || *number > 32767) {
            return false;
        }
        if (name == kRowHeight) {
            const auto anchor = list_->GetScrollOffset() / row_height_;
            row_height_       = *number;
            static_cast<void>(list_->SetRowHeight(row_height_));
            list_->ScrollTo(anchor * row_height_);
        } else {
            font_size_ = *number;
        }
        RefreshPresentation();
        return true;
    }
    if (name == kRowTextColor || name == kRowHoverColor || name == kRowSelectionColor ||
        name == kRowFocusColor || name == kRowDisabledColor) {
        const auto color = Detail::ParseColor(value);
        if (!color) {
            return false;
        }
        if (name == kRowTextColor) {
            text_color_ = *color;
        } else if (name == kRowDisabledColor) {
            disabled_row_color_ = *color;
        } else if (name == kRowFocusColor) {
            focus_color_ = *color;
        } else {
            (name == kRowHoverColor ? hover_color_ : selection_color_) = *color;
        }
        RefreshPresentation();
        return true;
    }
    if (name == kShowScrollbar || name == kSmoothScrolling || name.starts_with(kScrollbarPrefix)) {
        return list_->SetAttribute(name, value);
    }
    return ElementGroup::SetAttribute(name, value);
}

/**
 * @brief Change the horizontal step without rebuilding the model or reading labels.
 * @param indent Logical pixels per level.
 * @return True for a finite nonnegative value.
 */
bool TreeView::SetIndent(float indent) {
    if (reading_model_ || !std::isfinite(indent) || indent < 0 || indent > 32767) {
        return false;
    }
    if (indent_ != indent) {
        indent_ = indent;
        for (const auto& [rank, row] : list_->rows_) {
            static_cast<void>(rank);
            list_->MarkChildPaintDirty(*row);
        }
        list_->Invalidate();
    }
    return true;
}

/**
 * @brief Read the nominal horizontal step.
 * @return Logical pixels per nesting level.
 */
float TreeView::GetIndent() const noexcept {
    return indent_;
}

/**
 * @brief Validate and replace the logical model while retaining a surviving selection and anchor.
 * @param nodes Preorder forest.
 * @param readLabel Optional text provider.
 * @return True on successful installation.
 */
bool TreeView::SetNodes(std::span<const TreeNode> nodes, ReadLabel readLabel) {
    if (reading_model_) {
        return false;
    }
    auto next = Detail::TreeModel::Create(nodes);
    if (!next) {
        return false;
    }
    CancelScrollAnimation();
    CancelDrag();
    const auto rowOffset = list_->GetScrollOffset() / row_height_;
    const auto oldRow    = static_cast<std::size_t>(rowOffset);
    const auto anchor    = GetVisibleNode(oldRow);
    const auto before    = selection_;
    const auto oldCount  = GetSelectedCount();
    if (binding_) {
        selected_->SetPoints({});
    } else if (model_) {
        selected_->Remap(*model_, *next);
    }

    /*
     * Retire the old row binder before changing the mapping it addresses.
     */
    static_cast<void>(list_->SetItems(0, {}, {}));
    model_      = std::move(next);
    read_label_ = std::move(readLabel);
    ReconcileSelection();
    const auto   newRow = anchor ? GetVisibleIndex(*anchor) : std::nullopt;
    const double offset = newRow ? (*newRow + (rowOffset - oldRow)) * row_height_ : 0;
    list_->ScrollTo(offset);
    static_cast<void>(list_->SetItems(
        GetVisibleCount(),
        [] { return std::make_shared<Detail::TreeRow>(); },
        [this](Element& row, std::size_t rank) {
            static_cast<Detail::TreeRow&>(row).Bind(*this, model_->Select(rank));
        }));
    SyncProjection(before, GetSelectedCount() != oldCount);
    if (HasEventSubscriber(kNodesChanged)) {
        static_cast<void>(EmitEvent(kNodesChanged, static_cast<double>(nodes.size())));
    }
    return true;
}

/**
 * @brief Validate the entire batch on a staging topology and publish it once.
 * @param edits Ordered operations.
 * @return True for an atomically committed batch.
 */
bool TreeView::ApplyEdits(std::span<const TreeEdit> edits) {
    if (reading_model_) {
        return false;
    }
    if (edits.empty()) {
        return true;
    }
    const auto nodes = Detail::ApplyTreeEdits(model_.get(), edits);
    return nodes && SetNodes(*nodes, read_label_);
}

/**
 * @brief Insert a preorder forest using the same validation as multi-operation batches.
 * @param nodes Relative preorder node data.
 * @param target Optional insertion target.
 * @param where Relative insertion location.
 * @return True on successful insertion.
 */
bool TreeView::InsertNodes(
    std::span<const TreeNode>    nodes,
    std::optional<std::uint64_t> target,
    TreePlacement                where) {
    const TreeEdit insert{
        .kind_ = TreeEdit::Kind::INSERT, .target_ = target, .placement_ = where, .nodes_ = nodes};
    return ApplyEdits(std::span(&insert, 1));
}

/**
 * @brief Remove a logical node together with its subtree.
 * @param id Node identity.
 * @return True on successful removal.
 */
bool TreeView::RemoveNode(std::uint64_t id) {
    const TreeEdit remove{.kind_ = TreeEdit::Kind::REMOVE, .target_ = id, .nodes_ = {}};
    return ApplyEdits(std::span(&remove, 1));
}

/**
 * @brief Clear descendants in one structural transaction.
 * @param id Parent node identity.
 * @return True when the parent exists.
 */
bool TreeView::ClearChildren(std::uint64_t id) {
    const auto index = model_ ? model_->Find(id) : Detail::TreeModel::no_node_;
    if (reading_model_ || index == Detail::TreeModel::no_node_) {
        return false;
    }
    if (!model_->HasChildren(index)) {
        return true;
    }
    const TreeEdit clear{.kind_ = TreeEdit::Kind::CLEAR_CHILDREN, .target_ = id, .nodes_ = {}};
    return ApplyEdits(std::span(&clear, 1));
}

/**
 * @brief Remove the whole data model while preserving its configured presentation readers.
 * @return True when the empty state was installed.
 */
bool TreeView::Clear() {
    return !reading_model_ && (GetNodeCount() == 0 || SetNodes({}, read_label_));
}

/**
 * @brief Update one enabled row in the visual, keyboard and accessibility projections.
 * @param id Stable node ID.
 * @param enabled New interaction state.
 * @return True for an existing node.
 */
bool TreeView::SetNodeEnabled(std::uint64_t id, bool enabled) {
    const auto index = model_ ? model_->Find(id) : Detail::TreeModel::no_node_;
    if (reading_model_ || index == Detail::TreeModel::no_node_) {
        return false;
    }
    if (model_->Get(index).enabled_ == enabled) {
        return true;
    }
    const auto before  = selection_;
    const bool changed = selected_->Remove(*model_, index, index + 1);
    model_->SetEnabled(index, enabled);
    if (!enabled && (drag_.source_ == id || drag_.target_ == id)) {
        CancelDrag();
    }
    ReconcileSelection();
    static_cast<void>(RefreshNode(id));
    if (changed) {
        RedrawSelection();
    }
    SyncProjection(before, changed);
    const auto event = enabled ? kNodeEnabled : kNodeDisabled;
    if (HasEventSubscriber(event)) {
        static_cast<void>(EmitEvent(event, std::to_string(id)));
    }
    return true;
}

/**
 * @brief Query the individual row state, independent of whether it is currently disclosed.
 * @param id Stable node ID.
 * @return True for an enabled existing row.
 */
bool TreeView::IsNodeEnabled(std::uint64_t id) const noexcept {
    const auto index = model_ ? model_->Find(id) : Detail::TreeModel::no_node_;
    return index != Detail::TreeModel::no_node_ && model_->Get(index).enabled_;
}

/**
 * @brief Replace a logical subtree with a new forest.
 * @param id Node identity.
 * @param nodes Relative preorder replacement.
 * @return True on successful replacement.
 */
bool TreeView::ReplaceNode(std::uint64_t id, std::span<const TreeNode> nodes) {
    const TreeEdit replace{.kind_ = TreeEdit::Kind::REPLACE, .target_ = id, .nodes_ = nodes};
    return ApplyEdits(std::span(&replace, 1));
}

/**
 * @brief Visit preorder entries and jump over collapsed subtrees when requested.
 * @param visit Read-only callback.
 * @param root Optional subtree root.
 * @param visibleOnly Whether to skip undisclosed descendants.
 * @return True when the requested traversal exists.
 */
bool TreeView::VisitNodes(
    const VisitNode&             visit,
    std::optional<std::uint64_t> root,
    bool                         visibleOnly) {
    if (!visit || reading_model_) {
        return false;
    }
    if (!model_) {
        return !root;
    }
    const auto first = root ? model_->Find(*root) : 0;
    if (first == Detail::TreeModel::no_node_) {
        return false;
    }
    if (root && visibleOnly && !model_->Rank(first)) {
        return true;
    }
    const auto end = root ? model_->End(first) : model_->Size();
    reading_model_ = true;
    const Common::ScopeExit done([this]() noexcept { reading_model_ = false; });
    for (auto index = first; index < end;) {
        const auto& node = model_->Get(index);
        if (!visit(node)) {
            break;
        }
        index = visibleOnly && !node.expanded_ ? model_->End(index) : index + 1;
    }
    return true;
}

/**
 * @brief Refresh the viewport when the application's on-demand icon source changes.
 * @param readIcon New icon source.
 */
void TreeView::SetIconProvider(ReadIcon readIcon) {
    if (!reading_model_) {
        read_icon_ = std::move(readIcon);
        RefreshPresentation();
    }
}

/**
 * @brief Replace both default icons and redraw the viewport.
 * @param file Shared image for ordinary rows, or null.
 * @param folder Shared image for branches, or null.
 */
void TreeView::SetDefaultIcons(sk_sp<SkImage> file, sk_sp<SkImage> folder) {
    if (!reading_model_) {
        file_icon_   = std::move(file);
        folder_icon_ = std::move(folder);
        RefreshPresentation();
    }
}

/**
 * @brief Enable pointer-driven moves and retire an active drag when disabled.
 * @param enabled Whether row dragging is allowed.
 */
void TreeView::SetDragEnabled(bool enabled) {
    if (!reading_model_) {
        drag_enabled_ = enabled;
        if (!enabled) {
            CancelDrag();
        }
    }
}

/**
 * @brief Replace the optional pointer drop policy.
 * @param filter Read-only permission callback.
 */
void TreeView::SetDropFilter(CanDrop filter) {
    if (!reading_model_) {
        can_drop_ = std::move(filter);
        if (drag_.active_) {
            UpdateDrag(drag_.point_, true);
        }
    }
}

/**
 * @brief Update the collapsed-ancestor index and keep the leading logical row anchored.
 * @param id Stable branch identity.
 * @param expanded New disclosure state.
 * @return True for a known branch.
 */
bool TreeView::SetExpanded(std::uint64_t id, bool expanded) {
    if (!model_ || reading_model_) {
        return false;
    }
    const auto branch = model_->Find(id);
    if (branch == Detail::TreeModel::no_node_ || !model_->CanExpand(branch)) {
        return false;
    }
    if (model_->Get(branch).expanded_ == expanded) {
        return true;
    }
    const auto changed = model_->Rank(branch);
    if (!changed) {
        model_->SetExpanded(branch, expanded);
    } else {
        const auto rowOffset         = list_->GetScrollOffset() / row_height_;
        const auto oldRow            = static_cast<std::size_t>(rowOffset);
        const auto anchor            = model_->Select(std::min(oldRow, model_->VisibleCount() - 1));
        const auto previousSelection = selection_;
        bool       membershipChanged = selected_->Remove(*model_, branch + 1, model_->End(branch));
        const bool primaryConcealed =
            !expanded && selection_ && model_->Contains(branch, model_->Find(*selection_));
        model_->SetExpanded(branch, expanded);
        if (primaryConcealed && GetSelectedCount() == 0 && IsNodeEnabled(id)) {
            membershipChanged |= selected_->SetRange(*model_, branch, branch + 1);
            selection_ = id;
        }
        ReconcileSelection();
        const auto   newRow = model_->Rank(anchor);
        const double offset = newRow ? (*newRow + (rowOffset - oldRow)) * row_height_
                                     : *changed * static_cast<double>(row_height_);
        list_->ReplaceUniformProjection(GetVisibleCount(), offset, *changed);
        if (membershipChanged) {
            RedrawSelection();
        }
        SyncProjection(previousSelection, membershipChanged);
    }
    if (HasEventSubscriber(expanded ? kNodeExpanded : kNodeCollapsed)) {
        static_cast<void>(EmitEvent(expanded ? kNodeExpanded : kNodeCollapsed, std::to_string(id)));
    }
    return true;
}

/**
 * @brief Read the disclosure state of a known branch.
 * @param id Node identity.
 * @return True for an expanded branch.
 */
bool TreeView::IsExpanded(std::uint64_t id) const noexcept {
    const auto index = model_ ? model_->Find(id) : Detail::TreeModel::no_node_;
    return index != Detail::TreeModel::no_node_ && model_->CanExpand(index) &&
           model_->Get(index).expanded_;
}

/**
 * @brief Change selection mode and retain only the primary row when returning to single mode.
 * @param enabled Whether multiple rows can be selected.
 */
void TreeView::SetMultiSelect(bool enabled) {
    if (!reading_model_ && multi_select_ != enabled) {
        multi_select_ = enabled;
        if (binding_) {
            PullSelection();
            return;
        }
        if (!enabled) {
            static_cast<void>(Select(selection_));
        }
    }
}

/**
 * @brief Read the active selection policy.
 * @return True for multiple selection mode.
 */
bool TreeView::IsMultiSelect() const noexcept {
    return multi_select_;
}

/**
 * @brief Validate stable IDs and replace the selected set in one update.
 * @param ids Enabled, visible node IDs.
 * @return True if all IDs fit the current selection mode.
 */
bool TreeView::SetSelectedNodes(std::span<const std::uint64_t> ids) {
    if (reading_model_) {
        return false;
    }
    if (ids.empty()) {
        return Select(std::nullopt);
    }
    if (!model_) {
        return false;
    }
    std::vector<std::uint32_t> positions;
    positions.reserve(ids.size());
    for (const auto id : ids) {
        const auto index = model_->Find(id);
        if (index == Detail::TreeModel::no_node_ || !model_->Rank(index, true)) {
            return false;
        }
        positions.push_back(index);
    }
    std::ranges::sort(positions);
    const auto duplicates = std::ranges::unique(positions);
    positions.erase(duplicates.begin(), duplicates.end());
    if (positions.size() > 1 && !multi_select_) {
        return false;
    }
    const auto previous = selection_;
    const bool changed  = selected_->SetPoints(positions);
    selection_ = focused_node_ = selection_anchor_ = ids.back();
    RedrawSelection();
    NotifySelection(previous, changed);
    return true;
}

/**
 * @brief Replace selection with the interactive rows between two visible endpoints.
 * @param first Fixed range anchor.
 * @param last Active range endpoint.
 * @return True for valid endpoints in multiple selection mode.
 */
bool TreeView::SelectRange(std::uint64_t first, std::uint64_t last) {
    if (reading_model_ || !multi_select_ || !model_) {
        return false;
    }
    const auto anchor = model_->Find(first);
    const auto active = model_->Find(last);
    if (anchor == Detail::TreeModel::no_node_ || active == Detail::TreeModel::no_node_ ||
        !model_->Rank(anchor, true) || !model_->Rank(active, true)) {
        return false;
    }
    const auto previous = selection_;
    const bool changed =
        selected_->SetRange(*model_, std::min(anchor, active), std::max(anchor, active) + 1);
    selection_anchor_ = first;
    selection_ = focused_node_ = last;
    RedrawSelection();
    NotifySelection(previous, changed);
    return true;
}

/**
 * @brief Toggle one row while retaining the rest of the selected set.
 * @param id Enabled, visible node ID.
 * @return True when toggled in multiple selection mode.
 */
bool TreeView::ToggleSelection(std::uint64_t id) {
    if (reading_model_ || !multi_select_ || !model_) {
        return false;
    }
    const auto index = model_->Find(id);
    if (index == Detail::TreeModel::no_node_ || !model_->Rank(index, true)) {
        return false;
    }
    const auto previous = selection_;
    selected_->Toggle(*model_, index);
    if (selected_->Contains(index)) {
        selection_ = id;
    } else if (selection_ == id) {
        selection_ = GetFirstSelectedNode();
    }
    focused_node_ = selection_anchor_ = id;
    RedrawSelection();
    NotifySelection(previous, true);
    return true;
}

/**
 * @brief Check selection for a stable ID in the current interactive projection.
 * @param id Node identity.
 * @return True for a selected enabled, visible row.
 */
bool TreeView::IsNodeSelected(std::uint64_t id) const noexcept {
    if (!model_) {
        return false;
    }
    const auto index = model_->Find(id);
    return index != Detail::TreeModel::no_node_ && selected_->Contains(index) &&
           model_->Rank(index, true).has_value();
}

/**
 * @brief Read the cached selection count.
 * @return Number of selected rows.
 */
std::size_t TreeView::GetSelectedCount() const noexcept {
    return selected_->Count();
}

/**
 * @brief Stream selected node IDs in display order.
 * @param visit Callback returning false to stop.
 * @return True when enumeration was accepted.
 */
bool TreeView::VisitSelection(const std::function<bool(std::uint64_t)>& visit) {
    if (!visit || reading_model_) {
        return false;
    }
    if (model_) {
        reading_model_ = true;
        const Common::ScopeExit reset([this]() noexcept { reading_model_ = false; });
        selected_->Visit(
            *model_, [&](std::uint32_t index) { return visit(model_->Get(index).id_); });
    }
    return true;
}

/**
 * @brief Replace the entire selection with one row or clear it.
 * @param id Visible, enabled node identity, or empty to clear.
 * @return True when the selection was accepted.
 */
bool TreeView::Select(std::optional<std::uint64_t> id) {
    if (reading_model_ || (id && (!GetVisibleIndex(*id) || !IsNodeEnabled(*id)))) {
        return false;
    }
    const auto previous      = selection_;
    const auto previousFocus = GetFocusNode();
    const auto oldCount      = GetSelectedCount();
    bool       changed       = false;
    if (id) {
        const auto index = model_->Find(*id);
        changed          = selected_->SetRange(*model_, index, index + 1);
    } else {
        changed = selected_->SetPoints({});
    }
    selection_ = focused_node_ = selection_anchor_ = id;
    if (oldCount > 1) {
        RedrawSelection();
    } else {
        RedrawRow(previous);
        RedrawRow(previousFocus);
        RedrawRow(GetFocusNode());
    }
    NotifySelection(previous, changed);
    return true;
}

/**
 * @brief Return the primary selected ID.
 * @return Displayed primary selection or no value.
 */
std::optional<std::uint64_t> TreeView::GetSelection() const noexcept {
    return selection_;
}

/**
 * @brief Search the indexed application source or scan labels without realizing rows.
 * @param query Nonempty UTF-8 substring.
 * @param options Search direction and scope.
 * @return Matching stable ID, if any.
 */
std::optional<std::uint64_t> TreeView::FindNext(
    std::string_view         query,
    const TreeSearchOptions& options) {
    if (query.empty() || !model_ || reading_model_) {
        return std::nullopt;
    }
    const auto count = options.visible_only_ ? model_->VisibleCount() : model_->Size();
    if (count == 0) {
        return std::nullopt;
    }
    reading_model_ = true;
    const Common::ScopeExit done([this]() noexcept { reading_model_ = false; });
    if (search_provider_) {
        const auto result = search_provider_(query, options);
        if (result &&
            (options.visible_only_ ? GetVisibleIndex(*result).has_value()
                                   : model_->Find(*result) != Detail::TreeModel::no_node_)) {
            return result;
        }
        return std::nullopt;
    }

    const auto asciiQuery = IsAscii(query);
    const auto upper      = !options.case_sensitive_ && !asciiQuery ? UpperText(query) : SkString{};
    const std::string_view needle =
        upper.isEmpty() ? query : std::string_view(upper.c_str(), upper.size());
    const auto after = options.after_ ? model_->Find(*options.after_) : Detail::TreeModel::no_node_;
    auto       row   = options.backwards_ ? 0 : count - 1;
    if (after != Detail::TreeModel::no_node_) {
        if (!options.visible_only_) {
            row = after;
        } else if (const auto visible = model_->Rank(after)) {
            row = *visible;
        }
    }
    for (std::size_t remaining = count; remaining != 0; --remaining) {
        row = options.backwards_ ? (row == 0 ? count - 1 : row - 1)
                                 : (row == count - 1 ? 0 : row + 1);
        const auto index =
            options.visible_only_ ? model_->Select(row) : static_cast<std::uint32_t>(row);
        const auto id    = model_->Get(index).id_;
        const auto label = read_label_ ? read_label_(id) : std::to_string(id);
        if (options.case_sensitive_) {
            if (label.find(needle) != std::string::npos) {
                return id;
            }
            continue;
        }
        const auto             uppercase = IsAscii(label) ? SkString{} : UpperText(label);
        const std::string_view haystack =
            uppercase.isEmpty() ? std::string_view(label)
                                : std::string_view(uppercase.c_str(), uppercase.size());
        if (std::search(
                haystack.begin(),
                haystack.end(),
                needle.begin(),
                needle.end(),
                [](char lhs, char rhs) { return UpperAscii(lhs) == UpperAscii(rhs); }) !=
            haystack.end()) {
            return id;
        }
    }
    return std::nullopt;
}

/**
 * @brief Adopt or remove the caller's fast search index.
 * @param provider Optional pure search callback.
 */
void TreeView::SetSearchProvider(SearchProvider provider) {
    if (!reading_model_) {
        search_provider_ = std::move(provider);
    }
}

/**
 * @brief Locate, expose and select a match using one operation.
 * @param query UTF-8 substring.
 * @param search Search options.
 * @param scroll Scroll alignment and duration.
 * @return Stable matching ID, or no value when missing.
 */
std::optional<std::uint64_t> TreeView::SearchAndReveal(
    std::string_view         query,
    const TreeSearchOptions& search,
    TreeScrollOptions        scroll) {
    if (reading_model_) {
        return std::nullopt;
    }
    const auto result = FindNext(query, search);
    if (result && EnsureNodeVisible(*result, scroll)) {
        if (IsNodeEnabled(*result)) {
            static_cast<void>(Select(*result));
        }
        if (HasEventSubscriber(kNodeFound)) {
            static_cast<void>(EmitEvent(kNodeFound, std::to_string(*result)));
        }
        return result;
    }
    if (HasEventSubscriber(kSearchMiss)) {
        static_cast<void>(EmitEvent(kSearchMiss, std::string(query)));
    }
    return std::nullopt;
}

/**
 * @brief Position a disclosed node with double-precision logical coordinates.
 * @param id Visible node identity.
 * @param options Alignment and duration.
 * @return True when the node is in the projection.
 */
bool TreeView::ScrollToNode(std::uint64_t id, TreeScrollOptions options) {
    const auto rank = GetVisibleIndex(id);
    if (!rank || reading_model_) {
        return false;
    }
    const double top      = *rank * static_cast<double>(row_height_);
    const double offset   = list_->GetScrollOffset();
    const double viewport = list_->GetBounds().height();
    auto         target   = top;
    if (viewport > 0) {
        const auto spare = viewport - row_height_;
        switch (options.alignment_) {
        case TreeScrollAlignment::START:  break;
        case TreeScrollAlignment::CENTER: target -= spare / 2; break;
        case TreeScrollAlignment::END:    target -= spare; break;
        case TreeScrollAlignment::NEAREST:
            if (spare >= 0 && top >= offset) {
                target = std::max(offset, top - spare);
            }
            break;
        }
    }
    ScrollTo(target, options.duration_);
    return true;
}

/**
 * @brief Open all collapsed ancestors before moving the viewport to a node.
 * @param id Logical node ID, visible or hidden.
 * @param options Alignment and duration.
 * @return True when the node exists and can be revealed.
 */
bool TreeView::EnsureNodeVisible(std::uint64_t id, TreeScrollOptions options) {
    const auto index = model_ ? model_->Find(id) : Detail::TreeModel::no_node_;
    if (index == Detail::TreeModel::no_node_ || reading_model_) {
        return false;
    }
    const auto oldOffset = list_->GetScrollOffset() / row_height_;
    const auto row       = static_cast<std::size_t>(oldOffset);
    const auto anchor    = model_->Select(std::min(row, model_->VisibleCount() - 1));
    const auto changed   = model_->Reveal(index, [&](std::uint32_t branch) {
        static_cast<void>(selected_->Remove(*model_, branch + 1, model_->End(branch)));
    });
    if (changed) {
        const auto newRow = *model_->Rank(anchor);
        list_->ReplaceUniformProjection(
            GetVisibleCount(), (newRow + (oldOffset - row)) * row_height_, *changed);
    }
    const auto positioned = ScrollToNode(id, options);
    if (changed && HasEventSubscriber(kNodeRevealed)) {
        static_cast<void>(EmitEvent(kNodeRevealed, std::to_string(id)));
    }
    return positioned;
}

/**
 * @brief Check the actual viewport, independently of disclosure and overscan.
 * @param id Logical node identity.
 * @return True for any visible intersection.
 */
bool TreeView::IsNodeInViewport(std::uint64_t id) const noexcept {
    const auto row    = GetVisibleIndex(id);
    const auto extent = list_->GetBounds().height();
    if (!row || extent <= 0) {
        return false;
    }
    const auto top    = *row * static_cast<double>(row_height_);
    const auto offset = GetScrollOffset();
    return top < offset + extent && top + row_height_ > offset;
}

/**
 * @brief Move the scroll viewport immediately or ease it on native frames.
 * @param offset Absolute logical distance.
 * @param duration Optional animation time.
 */
void TreeView::ScrollTo(double offset, std::chrono::milliseconds duration) {
    if (reading_model_ || !std::isfinite(offset)) {
        return;
    }
    const auto revision = scroll_revision_ + 1;
    CancelScrollAnimation();
    if (scroll_revision_ != revision) {
        return;
    }
    const auto from = list_->GetScrollOffset();
    const auto to   = std::clamp(offset, 0.0, list_->GetScrollLimit());
    if (duration <= std::chrono::milliseconds::zero() || from == to || !HasDisplayClock() ||
        GetWindowAppearance().reduced_motion_) {
        list_->ScrollTo(offset);
        return;
    }

    /*
     * Cancel input momentum before the programmatic motion owns the offset.
     */
    list_->ScrollTo(from);
    scroll_animation_ = Animate(
        {.duration_ = duration, .easing_ = Easing::EaseInOut()},
        [this, from, to](Element&, double progress) {
            list_->ScrollTo(std::lerp(from, to, progress));
        },
        [this](Element&) {
            scroll_animation_ = 0;
            if (HasEventSubscriber(kScrollFinished)) {
                static_cast<void>(EmitEvent(kScrollFinished, GetScrollOffset()));
            }
        });
    if (scroll_animation_ == 0) {
        list_->ScrollTo(offset);
    } else if (HasEventSubscriber(kScrollStarted)) {
        static_cast<void>(EmitEvent(kScrollStarted, to));
    }
}

/**
 * @brief Retire programmatic motion at its current offset and notify listeners once.
 */
void TreeView::CancelScrollAnimation() {
    if (reading_model_) {
        return;
    }
    ++scroll_revision_;
    if (scroll_animation_ != 0) {
        static_cast<void>(CancelAnimation(std::exchange(scroll_animation_, 0)));
        if (HasEventSubscriber(kScrollCancelled)) {
            static_cast<void>(EmitEvent(kScrollCancelled, GetScrollOffset()));
        }
    }
}

/**
 * @brief Check whether native frames are still moving toward a programmatic destination.
 * @return True when a scroll track is active.
 */
bool TreeView::IsScrollAnimating() const noexcept {
    return HasAnimation(scroll_animation_);
}

/**
 * @brief Return the current viewport offset.
 * @return Logical pixels from the beginning.
 */
double TreeView::GetScrollOffset() const noexcept {
    return list_->GetScrollOffset();
}

/**
 * @brief Rebind an existing logical node if it is realized.
 * @param id Stable node identity.
 * @return True if the node exists and the model is available.
 */
bool TreeView::RefreshNode(std::uint64_t id) {
    if (reading_model_ || !model_) {
        return false;
    }
    const auto index = model_->Find(id);
    if (index == Detail::TreeModel::no_node_) {
        return false;
    }
    const auto row = model_->Rank(index);
    return !row || list_->RefreshItem(*row);
}

/**
 * @brief Count all nodes in the snapshot.
 * @return Total including hidden entries.
 */
std::size_t TreeView::GetNodeCount() const noexcept {
    return model_ ? model_->Size() : 0;
}

/**
 * @brief Count visible logical rows.
 * @return Projected count.
 */
std::size_t TreeView::GetVisibleCount() const noexcept {
    return model_ ? model_->VisibleCount() : 0;
}

/**
 * @brief Count rows instantiated by the viewport or overscan.
 * @return Number of attached rows.
 */
std::size_t TreeView::GetRealizedCount() const noexcept {
    return list_->GetRealizedCount();
}

/**
 * @brief Resolve a visible row into a stable node identity.
 * @param row Visible index.
 * @return ID or no value if out of bounds.
 */
std::optional<std::uint64_t> TreeView::GetVisibleNode(std::size_t row) const noexcept {
    return row < GetVisibleCount() ? std::optional(model_->Get(model_->Select(row)).id_)
                                   : std::nullopt;
}

/**
 * @brief Find a node's visible index.
 * @param id Node identity.
 * @return Row index or no value.
 */
std::optional<std::size_t> TreeView::GetVisibleIndex(std::uint64_t id) const noexcept {
    const auto index = model_ ? model_->Find(id) : Detail::TreeModel::no_node_;
    return index == Detail::TreeModel::no_node_ ? std::nullopt : model_->Rank(index);
}

/**
 * @brief Reject child insertion through the public view tree.
 * @param index Requested position.
 * @param child Requested child.
 * @return False.
 */
bool TreeView::InsertChild(std::size_t index, std::shared_ptr<Element> child) {
    static_cast<void>(index);
    static_cast<void>(child);
    return false;
}

/**
 * @brief Keep the row viewport attached.
 * @param child Requested child.
 * @return Empty.
 */
std::shared_ptr<Element> TreeView::RemoveChild(const Element& child) {
    static_cast<void>(child);
    return {};
}

/**
 * @brief Follow standard outline navigation using the active logical selection.
 * @param event Portable input command.
 * @return True for handled navigation and activation.
 */
bool TreeView::OnTextInput(const TextInputEvent& event) {
    if (!model_ || !IsEnabled() || reading_model_ || event.type_ != TextInputEvent::Type::COMMAND) {
        return false;
    }
    if (event.command_ == TextCommand::ESCAPE && IsScrollAnimating()) {
        CancelScrollAnimation();
        return true;
    }
    const auto count = model_->VisibleCount(true);
    if (count == 0 || (event.extend_ && !multi_select_)) {
        return false;
    }
    const auto focus     = focused_node_ ? focused_node_ : selection_;
    const auto current   = focus ? model_->Find(*focus) : model_->Select(0, true);
    const auto row       = *model_->Rank(current, true);
    const auto currentId = model_->Get(current).id_;
    auto       next      = row;
    switch (event.command_) {
    case TextCommand::UP:   next = row == 0 ? 0 : row - 1; break;
    case TextCommand::DOWN: next = focus || event.extend_ ? std::min(row + 1, count - 1) : 0; break;
    case TextCommand::HOME: next = 0; break;
    case TextCommand::END:  next = count - 1; break;
    case TextCommand::SELECT_ALL:
        if (multi_select_) {
            const auto previous = selection_;
            const auto changed =
                selected_->SetRange(*model_, 0, static_cast<std::uint32_t>(model_->Size()));
            selection_ = focused_node_ = selection_anchor_ = currentId;
            RedrawSelection();
            NotifySelection(previous, changed);
            return true;
        }
        return false;
    case TextCommand::LEFT:
        if (event.extend_) {
            return false;
        }
        if (focus) {
            if (IsExpanded(currentId)) {
                return SetExpanded(currentId, false);
            }
            for (auto parent = model_->Parent(current); parent != Detail::TreeModel::no_node_;
                 parent      = model_->Parent(parent)) {
                if (const auto enabledRank = model_->Rank(parent, true)) {
                    next = *enabledRank;
                    break;
                }
            }
        }
        break;
    case TextCommand::RIGHT:
        if (event.extend_) {
            return false;
        }
        if (focus && model_->CanExpand(current)) {
            if (!IsExpanded(currentId)) {
                return SetExpanded(currentId, true);
            }
            if (row + 1 < count && model_->Contains(current, model_->Select(row + 1, true))) {
                next = row + 1;
            }
        }
        break;
    case TextCommand::ENTER:
    case TextCommand::ACTIVATE:
        if (!event.extend_) {
            ActivateRow(*model_->Rank(current));
            return true;
        }
        return false;
    default: return false;
    }
    const auto id = model_->Get(model_->Select(next, true)).id_;
    static_cast<void>(ScrollToNode(id));
    return event.extend_ ? SelectRange(selection_anchor_.value_or(currentId), id) : Select(id);
}

/**
 * @brief Route clicks and drag gestures at the tree viewport rather than recyclable rows.
 * @param event Tree-local pointer input.
 * @return True while the tree has captured the primary pointer.
 */
bool TreeView::OnPointer(const PointerEvent& event) {
    if (event.type_ == PointerEvent::Type::CANCEL || !IsEnabled()) {
        const bool captured = drag_.source_.has_value();
        CancelDrag();
        return captured;
    }
    const auto point = SkPoint::Make(event.x_, event.y_);
    if (event.type_ == PointerEvent::Type::DOWN) {
        CancelDrag();
        drag_.source_ = PickNode(point);
        if (drag_.source_ && !IsNodeEnabled(*drag_.source_)) {
            drag_.source_.reset();
        }
        drag_.extend_selection_ = multi_select_ && event.extend_selection_;
        drag_.toggle_selection_ = multi_select_ && event.toggle_selection_;
        drag_.origin_           = point;
        drag_.point_            = point;
        return drag_.source_.has_value();
    }
    if (!drag_.source_) {
        return false;
    }
    if (event.type_ == PointerEvent::Type::MOVE) {
        if (!drag_.active_ && drag_enabled_ && !drag_.extend_selection_ &&
            !drag_.toggle_selection_ &&
            (std::abs(point.x() - drag_.origin_.x()) >= kDragThreshold ||
             std::abs(point.y() - drag_.origin_.y()) >= kDragThreshold)) {
            drag_.active_ = true;
        }
        if (drag_.active_) {
            UpdateDrag(point);
        }
        return true;
    }
    if (event.type_ != PointerEvent::Type::UP) {
        return false;
    }
    const auto source = *drag_.source_;
    if (drag_.active_) {
        UpdateDrag(point, true);
        const auto target = drag_.target_;
        const auto where  = drag_.placement_;
        CancelDrag();
        if (target) {
            DropSelection(source, *target, where);
        }
        return true;
    }
    const bool extend = drag_.extend_selection_;
    const bool toggle = drag_.toggle_selection_;
    CancelDrag();
    if (PickNode(point) == source) {
        const auto index    = model_->Find(source);
        const auto viewport = list_->GetBounds();
        const auto left =
            GetDisclosureLeft(model_->Get(index).depth_, list_->GetAccessibilityRowWidth());
        const auto x = point.x() - viewport.x();
        if (model_->CanExpand(index) && x >= left && x < left + kDisclosureWidth) {
            static_cast<void>(SetExpanded(source, !IsExpanded(source)));
        } else if (extend) {
            static_cast<void>(SelectRange(selection_anchor_.value_or(source), source));
        } else if (toggle) {
            static_cast<void>(ToggleSelection(source));
        } else {
            static_cast<void>(Select(source));
        }
    }
    return true;
}

/**
 * @brief Keep the selected set when requesting a menu on one of its rows.
 * @param point Coordinates in the tree viewport.
 * @return True if the configured row event handled the gesture.
 */
bool TreeView::OnContextMenu(SkPoint point) {
    const auto id = PickNode(point);
    if (!id || !IsNodeEnabled(*id) || !HasEventSubscriber(kNodeContextMenu)) {
        return false;
    }
    if (!IsNodeSelected(*id)) {
        static_cast<void>(Select(*id));
    } else {
        const auto previousFocus = GetFocusNode();
        focused_node_            = *id;
        RedrawRow(previousFocus);
        RedrawRow(*id);
    }
    if (!IsNodeSelected(*id)) {
        return false;
    }
    static_cast<void>(RequestFocus());
    static_cast<void>(EmitEvent(kNodeContextMenu, std::to_string(*id)));
    return true;
}

/**
 * @brief Stage the top-level selected subtrees in order and commit the drop atomically.
 * @param source Drag origin ID.
 * @param target Drop destination ID.
 * @param where Relative placement.
 */
void TreeView::DropSelection(std::uint64_t source, std::uint64_t target, TreePlacement where) {
    std::vector<TreeEdit> edits;
    const auto            add = [&](std::uint64_t id) {
        edits.push_back(
            {.kind_          = TreeEdit::Kind::MOVE,
                        .target_        = target,
                        .placement_     = where,
                        .source_        = id,
                        .nodes_         = {},
                        .expand_target_ = true});
    };
    if (GetSelectedCount() > 1 && IsNodeSelected(source)) {
        if (IsNodeSelected(target)) {
            return;
        }
        const auto    destination = model_->Find(target);
        std::uint32_t covered     = 0;
        bool          accepted    = true;
        {
            reading_model_ = true;
            const Common::ScopeExit reset([this]() noexcept { reading_model_ = false; });
            selected_->Visit(*model_, [&](std::uint32_t index) {
                if (index < covered) {
                    return true;
                }
                const auto id = model_->Get(index).id_;
                if (model_->Contains(index, destination) ||
                    (id != source && can_drop_ && !can_drop_(id, target, where))) {
                    accepted = false;
                    return false;
                }
                add(id);
                covered = model_->End(index);
                return true;
            });
        }
        if (!accepted || edits.empty()) {
            return;
        }
        if (where == TreePlacement::AFTER) {
            std::ranges::reverse(edits);
        }
    } else {
        add(source);
    }
    if (!ApplyEdits(edits)) {
        return;
    }
    if (edits.size() > 1 && HasEventSubscriber(kNodesMoved)) {
        static_cast<void>(EmitEvent(kNodesMoved, static_cast<double>(edits.size())));
    }
    if (HasEventSubscriber(kNodeMoved)) {
        const auto placement = where == TreePlacement::BEFORE  ? kBefore
                               : where == TreePlacement::AFTER ? kAfter
                                                               : kInside;
        static_cast<void>(EmitEvent(
            kNodeMoved,
            std::to_string(source) + kMoveSeparator + std::to_string(target) + kMoveSeparator +
                placement));
    }
}

/**
 * @brief Continuously scroll when a captured drag rests near an edge.
 * @param stamp Native frame timestamp.
 * @return True when another frame is needed for autoscroll.
 */
bool TreeView::OnFrame(Window::Clock::time_point stamp) {
    const auto speed = GetDragScrollSpeed();
    if (speed == 0) {
        return false;
    }
    const auto elapsed = std::chrono::duration<double>(stamp - drag_.tick_).count();
    drag_.tick_        = stamp;
    list_->ScrollTo(list_->GetScrollOffset() + speed * std::clamp(elapsed, 0.0, .05));
    UpdateDrag(drag_.point_);
    return GetDragScrollSpeed() != 0;
}

/**
 * @brief Refresh viewport paint when keyboard focus changes.
 * @param focused New focus state.
 */
void TreeView::OnFocusChanged(bool focused) {
    ElementGroup::OnFocusChanged(focused);
    if (!focused) {
        CancelDrag();
    }
    RedrawRow(GetFocusNode());
}

/**
 * @brief Read the application label while guarding against model mutation.
 * @param id Stable node identity.
 * @return UTF-8 name; an absent provider falls back to the ID.
 */
std::string TreeView::Describe(std::uint64_t id) {
    if (!read_label_ || reading_model_) {
        return std::to_string(id);
    }
    reading_model_ = true;
    const Common::ScopeExit done([this]() noexcept { reading_model_ = false; });
    return read_label_(id);
}

/**
 * @brief Resolve a realized row's custom icon before the shared fallback.
 * @param id Stable node identity.
 * @param branch Whether the row can be expanded.
 * @return Optional shared image.
 */
sk_sp<SkImage> TreeView::GetIcon(std::uint64_t id, bool branch) {
    if (!show_icons_) {
        return {};
    }
    if (read_icon_ && !reading_model_) {
        reading_model_ = true;
        const Common::ScopeExit done([this]() noexcept { reading_model_ = false; });
        if (auto icon = read_icon_(id)) {
            return icon;
        }
    }
    return branch ? folder_icon_ : file_icon_;
}

/**
 * @brief Limit visual indentation so deeply nested rows still show their content.
 * @param depth Logical nesting depth.
 * @param width Available row width.
 * @return Logical x coordinate of the disclosure slot.
 */
float TreeView::GetDisclosureLeft(std::uint32_t depth, float width) const noexcept {
    const auto iconWidth = show_icons_ ? kIconWidth : 0;
    const auto maximum =
        std::max(kInset, width - kDisclosureWidth - iconWidth - kMinimumLabelWidth);
    return std::min(maximum, kInset + static_cast<float>(depth) * indent_);
}

/**
 * @brief Resolve a pointer against the visible projection and double-precision offset.
 * @param point Point local to the tree.
 * @return Visible node under the pointer.
 */
std::optional<std::uint64_t> TreeView::PickNode(SkPoint point) const noexcept {
    const auto viewport = list_->GetBounds();
    if (!viewport.contains(point.x(), point.y()) ||
        point.x() >= viewport.x() + list_->GetAccessibilityRowWidth()) {
        return std::nullopt;
    }
    const auto row = (list_->GetScrollOffset() + point.y() - viewport.y()) / row_height_;
    return GetVisibleNode(static_cast<std::size_t>(row));
}

/**
 * @brief Evaluate the prospective drop with constant-time subtree containment checks.
 * @param point Latest pointer coordinates.
 * @param refreshFilter True at drop to validate any changed permission.
 */
void TreeView::UpdateDrag(SkPoint point, bool refreshFilter) {
    drag_.point_        = point;
    const auto viewport = list_->GetBounds();
    const auto source   = model_->Find(*drag_.source_);
    auto       target   = PickNode(point);
    auto       where    = TreePlacement::INSIDE;
    if (target && IsNodeEnabled(*target) && source != Detail::TreeModel::no_node_) {
        const auto index = model_->Find(*target);
        const auto row   = (list_->GetScrollOffset() + point.y() - viewport.y()) / row_height_;
        const auto part  = row - std::floor(row);
        if (!model_->CanExpand(index)) {
            where = part < .5 ? TreePlacement::BEFORE : TreePlacement::AFTER;
        } else if (part < kDropEdge) {
            where = TreePlacement::BEFORE;
        } else if (part > 1 - kDropEdge) {
            where = TreePlacement::AFTER;
        }
        if (source == index || model_->Contains(source, index) ||
            (selected_->Contains(source) && selected_->Contains(index))) {
            target.reset();
        } else if (
            can_drop_ && (refreshFilter || target != drag_.target_ || where != drag_.placement_)) {
            reading_model_ = true;
            const Common::ScopeExit done([this]() noexcept { reading_model_ = false; });
            if (!can_drop_(*drag_.source_, *target, where)) {
                target.reset();
            }
        }
    } else {
        target.reset();
    }
    if (target != drag_.target_ || where != drag_.placement_) {
        const auto previous = drag_.target_;
        drag_.target_       = target;
        drag_.placement_    = where;
        RedrawRow(previous);
        RedrawRow(target);
    }

    const bool scroll       = GetDragScrollSpeed() != 0;
    const bool wasScrolling = drag_.tick_ != Window::Clock::time_point{};
    SetFrameUpdatesEnabled(scroll);
    if (scroll && !wasScrolling) {
        drag_.tick_ = Window::Clock::now();
        Invalidate();
    } else if (!scroll) {
        drag_.tick_ = {};
    }
}

/**
 * @brief Reset pointer gesture state and remove its viewport indicator.
 */
void TreeView::CancelDrag() {
    const auto target = drag_.target_;
    drag_             = {};
    SetFrameUpdatesEnabled(false);
    RedrawRow(target);
}

/**
 * @brief Derive a limited scroll speed from the pointer's distance into an edge margin.
 * @return Pixels per second, zero when there is no available movement.
 */
double TreeView::GetDragScrollSpeed() const noexcept {
    if (!drag_.active_) {
        return 0;
    }
    const auto viewport = list_->GetBounds();
    if (drag_.point_.x() < viewport.left() || drag_.point_.x() >= viewport.right()) {
        return 0;
    }
    const auto margin  = std::min(kScrollMargin, viewport.height() * .25f);
    const auto pointer = drag_.point_.y();
    if (margin <= 0) {
        return 0;
    }
    if (pointer < viewport.top() + margin && list_->GetScrollOffset() > 0) {
        return -kMaxDragScroll * std::min(1.f, (viewport.top() + margin - pointer) / margin);
    }
    if (pointer > viewport.bottom() - margin &&
        list_->GetScrollOffset() < list_->GetScrollLimit()) {
        return kMaxDragScroll * std::min(1.f, (pointer - viewport.bottom() + margin) / margin);
    }
    return 0;
}

/**
 * @brief Redraw a pooled row without invoking either application data provider.
 * @param id Logical node ID, or no value.
 */
void TreeView::RedrawRow(std::optional<std::uint64_t> id) {
    if (const auto row = id ? GetVisibleIndex(*id) : std::nullopt) {
        const auto found = list_->rows_.find(*row);
        if (found != list_->rows_.end()) {
            list_->MarkChildPaintDirty(*found->second);
            list_->Invalidate();
        }
    }
}

/**
 * @brief Keep focus visible before the user selects a row.
 * @return Selected node or the leading node in the viewport.
 */
std::optional<std::uint64_t> TreeView::GetFocusNode() const noexcept {
    if (focused_node_) {
        return focused_node_;
    }
    if (selection_) {
        return selection_;
    }
    const auto row = static_cast<std::size_t>(list_->GetScrollOffset() / row_height_);
    const auto id  = GetVisibleNode(row);
    return id && IsNodeEnabled(*id) ? id : std::nullopt;
}

/**
 * @brief Refresh row presentation without touching hidden model data.
 */
void TreeView::RefreshPresentation() {
    static_cast<void>(list_->RefreshItems(0, GetVisibleCount()));
    Invalidate();
}

/**
 * @brief Invalidate realized rows without calling application label or icon providers.
 */
void TreeView::RedrawSelection() {
    for (const auto& [rank, row] : list_->rows_) {
        static_cast<void>(rank);
        list_->MarkChildPaintDirty(*row);
    }
    list_->Invalidate();
}

/**
 * @brief Obtain the first surviving selected ID without visiting its interval.
 * @return Stable selected ID, or no value.
 */
std::optional<std::uint64_t> TreeView::GetFirstSelectedNode() const noexcept {
    const auto index = model_ ? selected_->First(*model_) : std::nullopt;
    return index ? std::optional(model_->Get(*index).id_) : std::nullopt;
}

/**
 * @brief Resolve the active cursor and anchor after a model projection update.
 */
void TreeView::ReconcileSelection() {
    if (selection_ && !IsNodeSelected(*selection_)) {
        selection_.reset();
    }
    if (!selection_) {
        selection_ = GetFirstSelectedNode();
    }
    if (focused_node_ && (!GetVisibleIndex(*focused_node_) || !IsNodeEnabled(*focused_node_))) {
        focused_node_ = selection_;
    }
    if (selection_anchor_ &&
        (!GetVisibleIndex(*selection_anchor_) || !IsNodeEnabled(*selection_anchor_))) {
        selection_anchor_ = focused_node_;
    }
}

/**
 * @brief Emit a count change notification and preserve the legacy primary ID event.
 * @param previous Primary selection before the change.
 * @param membershipChanged Whether the selected set changed.
 */
void TreeView::NotifySelection(std::optional<std::uint64_t> previous, bool membershipChanged) {
    if (binding_ && binding_->projecting_) {
        binding_->membership_changed_ |= membershipChanged;
        return;
    }
    const auto primary = selection_;
    if (binding_ && (membershipChanged || previous != primary)) {
        PushSelection();
    }
    if (membershipChanged && HasEventSubscriber(kSelectionSetChanged)) {
        static_cast<void>(EmitEvent(kSelectionSetChanged, static_cast<double>(GetSelectedCount())));
    }
    if (selection_ == primary && primary != previous && HasEventSubscriber(kSelectionChanged)) {
        static_cast<void>(
            EmitEvent(kSelectionChanged, primary ? std::to_string(*primary) : std::string{}));
    }
}

/**
 * @brief Focus and invoke the node under keyboard or accessible activation.
 * @param row Visible row index.
 */
void TreeView::ActivateRow(std::size_t row) {
    if (const auto id = GetVisibleNode(row); id && IsEnabled() && IsNodeEnabled(*id)) {
        static_cast<void>(ScrollToNode(*id));
        if ((IsNodeSelected(*id) || Select(*id)) && IsNodeSelected(*id) &&
            HasEventSubscriber(kNodeActivated)) {
            static_cast<void>(EmitEvent(kNodeActivated, std::to_string(*id)));
        }
    }
}

}
