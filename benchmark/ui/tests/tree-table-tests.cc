/** Tree projection, virtual cells and input through the same routes as the host. */
#include "ui/ui.h"
#include "ui/view/views.h"
#include "include/core/SkSurface.h"
#include "include/core/SkCanvas.h"
#include "table-window.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <random>

#if !defined(XOS_UI_DISABLE_VIEW_TREE_TABLE_VIEW)
namespace {
using namespace XOS::UI;
using Cell   = TableView::Cell;
using Change = DataModel::Change;

#define VERIFY(...)                                                                          \
    do {                                                                                     \
        if (!(__VA_ARGS__)) {                                                                \
            std::fprintf(                                                                    \
                stderr, "Tree table check failed at line %d: %s\n", __LINE__, #__VA_ARGS__); \
            std::abort();                                                                    \
        }                                                                                    \
    } while (false)

void CheckProjection() {
    constexpr TreeNode nodes[] = {
        {UINT64_MAX, 0, true},
        {89, 1, false},
        {3, 2, true},
        {0, 3},
        {90, 1, false, false},
        {12, 1},
        {77, 0, false, true, true}
    };
    auto  model = std::make_shared<DataModel>();
    auto& sel   = model->Selection();
    VERIFY(model->ResetRange(14) && sel.Select(12) && model->SetNodes(nodes));
    VERIFY(model->IsHierarchical() && model->GetNodeCount() == 7 && model->Count() == 5);
    VERIFY(sel.Current() == 12 && model->IdAt(0) == UINT64_MAX && model->IndexOf(12) == 3);
    VERIFY(model->ParentId(0) == 3 && !model->IndexOf(0) && model->CanExpand(89));
    VERIFY(model->CanExpand(77) && !model->CanExpand(12) && !model->ParentId(UINT64_MAX));
    VERIFY(!model->IsRowEnabled(90) && !sel.Select(90) && !sel.Select(0));
    VERIFY(
        !model->Reset({}) && !model->ResetRange(12) && !model->Erase(0) && !model->Insert(1, {}) &&
        !model->Move(0, 1, 3));
    VERIFY(model->EnabledRow(2, true) == 3 && model->EnabledRow(2, false) == 1);
    VERIFY(!model->SetExpanded(12, true) && !model->SetExpanded(193, true));
    const auto         version = model->Revision();
    constexpr TreeNode dup[] =
        {
            {78, 0},
            {78, 0}
    },
                       depth[] = {{5, 0}, {77, 2}};
    VERIFY(!model->SetNodes(dup) && !model->SetNodes(depth) && model->Revision() == version);
    VERIFY(model->SetExpanded(77, true) && model->GetNode(77)->expanded_ && model->Count() == 5);
    const auto request = model->BeginRequest();
    VERIFY(sel.SelectAll() && sel.Count() == 4 && !sel.Contains(90));
    std::optional<Change> retained;
    auto                  observer = model->Observe([&](const Change& change) {
        VERIFY(!model->SetExpanded(89, true) && !sel.Clear());
        if (!retained) {
            retained = change;
        }
    });
    VERIFY(
        model->SetExpanded(89, true) && model->Count() == 7 && sel.Count() == 4 &&
        !sel.Contains(3) && !sel.Contains(0));
    VERIFY(
        retained && retained->first_ == 2 && retained->count_ == 2 &&
        retained->kind_ == Change::Kind::INSERT);
    VERIFY(
        sel.Select(0) && model->SetExpanded(89, false) && sel.Count() == 1 && sel.Current() == 89);
    VERIFY(
        model->SetExpanded(UINT64_MAX, false) && model->Count() == 2 &&
        sel.Current() == UINT64_MAX);
    VERIFY(
        model->RevealNode(0) && model->Count() == 7 && model->IndexOf(0) == 3 &&
        !model->RevealNode(999));
    VERIFY(
        retained->PreviousId(0) == UINT64_MAX && retained->PreviousId(1) == 89 &&
        retained->PreviousId(2) == 90 && retained->PreviousId(4) == 77 && !retained->PreviousId(5));
    VERIFY(!model->ApplyNodes(request, nodes));
    const auto current = model->BeginRequest();
    VERIFY(model->ApplyNodes(current, nodes) && !model->ApplyNodes(current, nodes));
    constexpr RowId ids[] = {12, UINT64_MAX, 89, 12};
    VERIFY(sel.Set(ids) && sel.Count() == 3 && sel.Current() == 12);
    std::vector<RowId> seen;
    VERIFY(sel.Visit([&](RowId id) {
        seen.push_back(id);
        return true;
    }));
    VERIFY(seen == std::vector<RowId>{UINT64_MAX, 89, 12});
    VERIFY(sel.Toggle(12) && !sel.Contains(12) && sel.Count() == 2);
    VERIFY(sel.SelectRange(UINT64_MAX, 12) && sel.Count() == 3 && !sel.Contains(90));
    constexpr TreeNode reordered[] = {
        {12, 0},
        {UINT64_MAX, 0, true},
        {89, 1},
        {90, 1}
    };
    VERIFY(
        model->SetNodes(reordered) && sel.Count() == 3 && sel.Current() == 12 &&
        model->IdAt(0) == 12);
    VERIFY(model->SetNodes({}) && !model->Count() && !sel.Current() && !sel.Count());
}

// Differential test independent of the segment index. Include hidden parents,
// selections crossing hidden gaps and Change objects kept over subsequent edits.
void CheckRandomFolds() {
    std::mt19937          rng(317);
    std::vector<TreeNode> nodes;
    for (std::uint32_t i = 0; i < 173; ++i) {
        const auto depth = i ? std::min<unsigned>(nodes.back().depth_ + 1, rng() % 8) : 0;
        nodes.push_back({i * 17 + 5, depth, bool(rng() % 2), bool(rng() % 6), true});
    }
    const auto visible = [&] {
        std::vector<RowId> ids;
        unsigned           depth = 0;
        for (auto& n : nodes) {
            if (n.depth_ <= depth) {
                ids.push_back(n.id_);
                depth = n.depth_ + (n.expanded_ ? 1 : 0);
            }
        }
        return ids;
    };
    DataModel model;
    VERIFY(model.SetNodes(nodes));
    auto                  before = visible();
    std::optional<Change> saved;
    std::vector<RowId>    previous;
    auto                  observer  = model.Observe([&](const Change& change) {
        for (std::size_t i = 0; i < before.size(); ++i) {
            VERIFY(change.PreviousId(i) == before[i]);
        }
        VERIFY(!change.PreviousId(before.size()));
        if (rng() % 13 == 0) {
            saved    = change;
            previous = before;
        }
    });
    auto&                 selection = model.Selection();
    for (int step = 0; step < 1200; ++step) {
        auto& node = nodes[rng() % nodes.size()];
        if (step % 11 == 0) {
            VERIFY(selection.SelectAll());
        } else if (step % 7 == 0) {
            VERIFY(model.RevealNode(node.id_));
            auto depth = node.depth_;
            for (auto i = (&node - nodes.data()); i > 0 && depth; --i) {
                if (nodes[i - 1].depth_ < depth) {
                    nodes[i - 1].expanded_ = true;
                    --depth;
                }
            }
        } else if (node.enabled_) {
            node.expanded_ = !node.expanded_;
            VERIFY(model.SetExpanded(node.id_, node.expanded_));
        }
        before = visible();
        VERIFY(model.Count() == before.size());
        std::size_t selected = 0;
        for (std::size_t r = 0; r < before.size(); ++r) {
            const auto id = before[r];
            VERIFY(model.IdAt(r) == id && model.IndexOf(id) == r);
            if (selection.Contains(id)) {
                VERIFY(model.IsRowEnabled(id));
                ++selected;
            }
        }
        VERIFY(
            selected == selection.Count() &&
            (selected == 0 || (selection.Current() && selection.Contains(*selection.Current()))));
        if (saved) {
            for (std::size_t i = 0; i < previous.size(); ++i) {
                VERIFY(saved->PreviousId(i) == previous[i]);
            }
        }
    }
}

void CheckTreeTableInput() {
    constexpr TreeNode nodes[] = {
        {0, 0, true},
        {1, 1, false, false},
        {2, 1, true},
        {3, 2},
        {4, 1},
        {5, 0}
    };
    std::string name   = "Leaf";
    int         writes = 0;
    auto        model  = std::make_shared<DataModel>(
        [&](RowId id, std::size_t col) {
            return id == 3 && !col ? name : std::to_string(id * 10 + col);
        },
        [&](std::span<const DataModel::CellEdit> batch, std::string& error) {
            ++writes;
            if (batch.size() != 1 || batch.front().id_ != 3 || batch.front().value_.empty()) {
                error = "Required";
                return false;
            }
            name = batch.front().value_;
            return true;
        });
    VERIFY(model->SetNodes(nodes));
    auto scope = std::make_shared<Bindings>();
    VERIFY(
        scope->AddModel("outline", model) &&
        scope->AddModel("flat", std::make_shared<DataModel>()));
    LayoutOptions options{.bindings_ = scope};
    std::string   error;
    auto          view = std::dynamic_pointer_cast<TreeTableView>(BuildLayoutXml(
        "<TreeTableView bind-model='outline' column-editable='true|false' frozen-columns='1' "
        "column-widths='184|134' columns='File|Size' indent='18' show-icons='true' "
        "editable='true'/>",
        options,
        error));
    auto          code = std::dynamic_pointer_cast<TreeTableView>(BuildLayout(
        Builder::TreeTableView("outline", "File|Size")
            .Attr("column-widths", "184|134")
            .Attr("frozen-columns", "1")
            .Attr("column-editable", "true|false")
            .Attr("indent", "18")
            .Attr("show-icons", "true")
            .Attr("editable", "true"),
        options,
        error));
    VERIFY(
        code && view && view->GetDataModel() == model &&
        std::ranges::equal(code->GetColumns(), view->GetColumns()));
    VERIFY(!BuildLayoutXml("<TreeTableView bind-model='flat'/>", options, error) && !error.empty());
    VERIFY(!BuildLayoutXml("<TreeTableView indent='-1'/>", options, error));
    VERIFY(
        !view->SetIndent(NAN) && !view->SetAttribute("indent", "90") &&
        !view->SetAttribute("show-icons", "bad"));
    VERIFY(!view->SetAttribute("column-editable", "false|bad") && view->GetColumns()[0].editable_);
    const auto pixels = [](TreeTableView& v, YGDirection d) {
        auto image = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(320, 240));
        image->getCanvas()->clear(0xff777777);
        v.Layout({320, 240}, d);
        v.Paint(*image->getCanvas());
        SkPixmap pix;
        VERIFY(image->peekPixels(&pix));
        return std::string(static_cast<const char*>(pix.addr()), pix.computeByteSize());
    };
    for (auto d : {YGDirectionRTL, YGDirectionLTR}) {
        VERIFY(pixels(*code, d) == pixels(*view, d));
        const auto box = view->GetDisclosureBounds(2);
        VERIFY(box && (d == YGDirectionRTL ? box->centerX() > 260 : box->centerX() < 60));
        VERIFY(view->CellAt({box->centerX(), box->centerY()}) == Cell{2, 0});
    }
    auto window  = std::make_shared<Tests::TableWindow>();
    auto host    = ElementHost::Attach(window, view);
    auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(320, 240));
    VERIFY(host && surface);
    host->Draw(*surface->getCanvas(), window->GetMetrics());
    const auto key = [&](TextCommand cmd, bool ext = false) {
        return host->OnTextInput(MakeTextCommand(cmd, ext));
    };
    const auto acc = window->GetAccessibilityNode(*view);
    VERIFY(acc && acc->list_ && acc->list_->count_ == 6);
    const auto gen      = acc->list_->generation_;
    const auto branch   = window->GetAccessibilityRow(*view, {gen, 2});
    const auto disabled = window->GetAccessibilityRow(*view, {gen, 1});
    VERIFY(acc->list_->outline_ && branch && branch->row_level_ == 1 && branch->row_expandable_);
    VERIFY(
        branch && branch->expanded_ && disabled && !disabled->enabled_ &&
        !disabled->row_pressable_);
    VERIFY(!window->PerformAccessibilityRowAction(*view, {gen, 1}, AccessibilityAction::PRESS));
    int collapsed = 0, expanded = 0;
    view->AddEventListener("node-collapsed", [&](ViewEvent& event) {
        VERIFY(std::get<std::string>(event.GetValue()) == "2");
        ++collapsed;
    });
    view->AddEventListener("node-expanded", [&](ViewEvent&) { ++expanded; });
    VERIFY(view->SelectCell({3, 0}) && !view->SelectCell({1, 0}) && !view->GetDisclosureBounds(3));
    const auto box = view->GetDisclosureBounds(2);
    VERIFY(box);
    host->OnPointer({PointerEvent::Type::DOWN, box->centerX(), box->centerY()});
    host->OnPointer({PointerEvent::Type::UP, box->centerX(), box->centerY()});
    VERIFY(
        collapsed == 1 && view->GetVisibleCount() == 5 && code->GetVisibleCount() == 5 &&
        !code->IsExpanded(2));
    VERIFY(view->GetCurrentCell() == Cell{2, 0} && !window->GetAccessibilityRow(*view, {gen, 2}));
    VERIFY(!window->PerformAccessibilityRowAction(*view, {gen, 2}, AccessibilityAction::EXPAND));
    const auto next = window->GetAccessibilityNode(*view);
    VERIFY(
        next && next->list_ &&
        window->PerformAccessibilityRowAction(
            *view, {next->list_->generation_, 2}, AccessibilityAction::EXPAND));
    VERIFY(expanded == 1 && view->SetExpanded(2, true) && expanded == 1);
    VERIFY(
        view->RequestFocus() && view->SelectCell({0, 0}) && key(TextCommand::DOWN) &&
        model->Selection().Current() == 2);
    VERIFY(
        key(TextCommand::LEFT) && !view->IsExpanded(2) && key(TextCommand::RIGHT) &&
        view->IsExpanded(2));
    VERIFY(
        key(TextCommand::RIGHT) && model->Selection().Current() == 3 && key(TextCommand::LEFT) &&
        model->Selection().Current() == 2);
    VERIFY(
        key(TextCommand::RIGHT) && key(TextCommand::RIGHT, true) && view->IsCellSelected({3, 1}) &&
        view->CopySelection() == "Leaf\t31");
    VERIFY(!view->BeginEdit() && !view->Paste("123") && !writes);
    VERIFY(view->SelectCell({3, 0}) && !view->Paste("a\tb") && !writes);
    VERIFY(view->BeginEdit());
    const auto editor = std::dynamic_pointer_cast<TextField>(host->GetFocusedElement());
    VERIFY(
        editor && editor->SetText("") && !view->SetExpanded(2, false) && view->IsEditing() &&
        view->IsExpanded(2));
    VERIFY(
        editor->SetText("New") && view->SetExpanded(2, false) && name == "New" &&
        !view->IsEditing());
    VERIFY(view->RevealCell({3, 0}) && code->IsExpanded(2) && view->GetVisibleIndex(3) == 3);
    VERIFY(view->SelectCell({3, 0}) && view->BeginEdit() && editor->SetText("lost"));
    VERIFY(model->SetExpanded(2, false) && !view->IsEditing() && name == "New");
    VERIFY(!view->SetDataModel(std::make_shared<DataModel>()) && view->GetDataModel() == model);
}

void CheckBoundList() {
    constexpr TreeNode nodes[] = {
        {0, 0, true},
        {1, 1, false, false},
        {2, 1},
        {3, 0, false, false}
    };
    auto model = std::make_shared<DataModel>();
    auto list  = std::make_shared<ListView>();
    auto tree  = std::make_shared<TreeTableView>();
    VERIFY(model->SetNodes(nodes) && list->SetDataModel(model) && tree->SetDataModel(model));
    auto window  = std::make_shared<Tests::TableWindow>();
    auto host    = ElementHost::Attach(window, list);
    auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(320, 240));
    VERIFY(host && surface);
    const auto draw = [&] { host->Draw(*surface->getCanvas(), window->GetMetrics()); };
    draw();
    const auto rows = window->GetAccessibilityNode(*list);
    VERIFY(
        rows && rows->list_ && rows->list_->count_ == 4 && !list->GetRealizedRow(1)->IsEnabled());
    VERIFY(!window->PerformAccessibilityRowAction(
        *list, {rows->list_->generation_, 1}, AccessibilityAction::PRESS));
    VERIFY(list->RequestFocus() && model->Selection().Select(0));
    const auto realized = list->GetRealizedCount();
    draw();
    SkPixmap focused;
    VERIFY(surface->peekPixels(&focused) && focused.getColor(0, 100) == window->GetAppearance().accent_ &&
           list->GetRealizedCount() == realized);
    VERIFY(
        host->OnTextInput(MakeTextCommand(TextCommand::DOWN)) && model->Selection().Current() == 2);
    VERIFY(tree->SetExpanded(0, false) && model->Selection().Current() == 0);
    draw();
    VERIFY(list->GetRealizedCount() == 2 && !list->GetRealizedRow(1)->IsEnabled());
    VERIFY(tree->SetExpanded(0, true));
    draw();
    VERIFY(list->GetRealizedCount() == 4 && list->GetRealizedRow(2)->IsEnabled());
    VERIFY(
        host->OnTextInput(MakeTextCommand(TextCommand::END)) && model->Selection().Current() == 2);
}

void CheckLargeTreeTable() {
    std::vector<TreeNode> nodes(1'000'000);
    for (std::uint32_t i = 0; i < nodes.size(); ++i) {
        nodes[i] = {42 + i, i ? 1u : 0u, !i};
    }
    auto        view  = std::make_shared<TreeTableView>();
    std::size_t reads = 0;
    VERIFY(view->SetNodes(nodes, [&](RowId id, std::size_t) {
        ++reads;
        VERIFY(!view->SetExpanded(42, false));
        return std::to_string(id);
    }));
    const auto                     model = view->GetDataModel();
    std::vector<TableView::Column> columns(4096, {"Name", 100});
    VERIFY(view->SetColumns(columns) && view->SetFrozenColumns(1) && view->SetRowHeight(24));
    view->Layout({320, 240});
    const auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(320, 240));
    const auto draw    = [&] { view->Paint(*surface->getCanvas()); };
    VERIFY(!reads && !model->IndexOf(41) && !model->IndexOf(UINT64_MAX));
    draw();
    const auto first = reads;
    draw();
    VERIFY(first == reads && reads <= 40);
    view->ScrollTo(200'010.5, 21'600'011.25);
    draw();
    VERIFY(
        reads - first <= 40 && view->GetRealizedCellCount() <= 40 &&
        view->GetVisibleNode(900000) == 900042);
    VERIFY(view->SelectCell({900042, 0}) && model->Selection().Count() == 1);
    const auto before = reads;
    VERIFY(
        view->SetExpanded(42, false) && view->GetScrollY() == 0 &&
        model->Selection().Current() == 42);
    VERIFY(view->RevealCell({900042, 0}) && view->GetCellBounds({900042, 0}) && reads == before);
    VERIFY(model->Selection().SelectAll() && model->Selection().Count() == nodes.size());
    VERIFY(
        view->SetExpanded(42, false) && model->Selection().Count() == 1 &&
        view->SetExpanded(42, true) && model->Selection().Count() == 1);
    for (std::uint32_t i = 0; i < nodes.size(); ++i) {
        nodes[i] = {i, i % 2, true};
    }
    VERIFY(view->SetNodes(nodes));
    view->ScrollTo(0, 24 * 2000 + 4.25);
    VERIFY(view->SetExpanded(128, false) && view->GetScrollY() == 24 * 1999 + 4.25);
    VERIFY(view->SetExpanded(128, true) && view->GetScrollY() == 24 * 2000 + 4.25);
    VERIFY(reads == before);
}
}
#endif

void CheckUITreeTable() {
#if !defined(XOS_UI_DISABLE_VIEW_TREE_TABLE_VIEW)
    CheckProjection();
    CheckRandomFolds();
    CheckTreeTableInput();
    CheckBoundList();
    CheckLargeTreeTable();
    std::puts(
        "PASS 1M x 4096 virtual tree table, snapshots, disclosure, keyboard, inline edit, RTL, XML "
        "and accessible rows");
#endif
}
