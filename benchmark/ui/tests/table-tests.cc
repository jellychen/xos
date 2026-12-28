/** Two-axis virtualization, editing, clipboard and accessible row regressions. */
#include "ui/ui.h"
#include "table-window.h"
#include "ui/view/views.h"
#include "ui/backend/key-event.h"
#include "include/core/SkSurface.h"
#include "include/core/SkCanvas.h"

#include <cstdio>
#include <cstdlib>
#include <map>
#include <random>

#if !defined(XOS_UI_DISABLE_VIEW_TABLE_VIEW)
namespace {
using namespace XOS::UI;
using Cell = TableView::Cell;
using Type = PointerEvent::Type;

#define VERIFY(...)                                                                              \
    do {                                                                                         \
        if (!(__VA_ARGS__)) {                                                                    \
            std::fprintf(stderr, "Table check failed at line %d: %s\n", __LINE__, #__VA_ARGS__); \
            std::abort();                                                                        \
        }                                                                                        \
    } while (false)

using XOS::UI::Tests::TableWindow;

void CheckTableGeometry() {
    std::size_t reads = 0;
    auto        data  = std::make_shared<DataModel>([&](RowId id, std::size_t col) {
        ++reads;
        return std::to_string(id) + "-" + std::to_string(col);
    });
    VERIFY(data->ResetRange(1'000'000));
    auto scope = std::make_shared<Bindings>();
    VERIFY(scope->AddModel("rows", data));
    const LayoutOptions options{.bindings_ = scope};
    std::string         error;
    auto                table = std::dynamic_pointer_cast<TableView>(BuildLayoutXml(
        "<TableView frozen-columns='1' column-widths='100|100|100|100' bind-model='rows' "
        "columns='File|Size|Type|Date' row-height='24' header-height='32' sortable='true'/>",
        options,
        error));
    if (!table) {
        std::fprintf(stderr, "%s\n", error.c_str());
    }
    auto code = std::dynamic_pointer_cast<TableView>(BuildLayout(
        Builder::TableView("rows", "File|Size|Type|Date")
            .Attr("column-widths", "100|100|100|100")
            .Attr("frozen-columns", "1")
            .Attr("row-height", "24")
            .Attr("header-height", "32")
            .Attr("sortable", "true"),
        options,
        error));
    VERIFY(table && code && table->GetDataModel() == data && code->GetDataModel() == data);
    VERIFY(std::ranges::equal(code->GetColumns(), table->GetColumns()));
    {
        const auto render = [](TableView& v) {
            auto image = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(320, 240));
            image->getCanvas()->clear(0xff111111);
            v.Layout({320, 240});
            v.ScrollTo(27.25, 78.5);
            v.Paint(*image->getCanvas());
            SkPixmap pixels;
            VERIFY(image->peekPixels(&pixels));
            return std::string(static_cast<const char*>(pixels.addr()), pixels.computeByteSize());
        };
        VERIFY(render(*table) == render(*code));
        table->ScrollTo(0, 0);
        reads = 0;
    }
    VERIFY(!BuildLayoutXml("<TableView columns='A||C'/>", options, error) && !error.empty());
    VERIFY(!BuildLayoutXml("<TableView columns='A|B' column-widths='45'/>", options, error));
    VERIFY(!BuildLayoutXml("<TableView bind-model='missing'/>", options, error));
    VERIFY(
        !table->SetAttribute("column-widths", "80|99|42|44") &&
        table->GetColumns()[0].width_ == 100);
    VERIFY(
        !table->SetColumnWidth(0, NAN) && !table->SetRowHeight(INFINITY) &&
        !table->SetFrozenColumns(5));
    VERIFY(!table->RequestSort(0) && !table->GetSort());
    VERIFY(!table->SetAttribute("columns", "a|") && !table->SetAttribute("frozen-columns", "1x"));
    VERIFY(!table->SetAttribute("columns", std::string_view("\xff", 1)));
    VERIFY(!table->SetAttribute("columns", std::string_view("a\0b", 3)));
    VERIFY(
        !table->SetAttribute("header-height", "-2") && !table->SetAttribute("resizable", "maybe"));
    std::vector<TableView::Column> columns(4096, {"Data", 100});
    VERIFY(table->SetColumns(columns));
    table->Layout({320, 240});
    const auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(320, 240));
    const auto draw    = [&] { table->Paint(*surface->getCanvas()); };
    VERIFY(reads == 0 && table->GetViewport() == TableView::Viewport{0, 9, 1, 1, 4});
    draw();
    VERIFY(reads == 36 && table->GetRealizedCellCount() == 36);
    // Painting the same bounds may revisit text but cannot fetch the model again.
    draw();
    VERIFY(reads == 36 && !table->CellAt({0, 12}) && !table->CellAt({310, 44}));
    table->ScrollTo(0, 24);
    draw();
    VERIFY(reads == 40);
    table->ScrollTo(100, 24);
    draw();
    VERIFY(
        reads == 49 && table->CellAt({99, 32}) == Cell{1, 0} &&
        table->CellAt({100, 32}) == Cell{1, 2});
    const auto before = reads;
    table->ScrollTo(200'010.5, 21'600'011.25);
    draw();
    VERIFY(reads - before <= 40 && table->GetRealizedCellCount() <= 40);
    const auto v = table->GetViewport();
    VERIFY(v == TableView::Viewport{900000, 900009, 1, 2001, 2004});
    VERIFY(
        table->CellAt({12, 34}) == Cell{900000, 0} &&
        table->CellAt({108, 60}) == Cell{900001, 2001});
    VERIFY(!table->GetCellBounds({900000, 1}));
    const auto rect = table->GetCellBounds({900000, 2001});
    VERIFY(rect && rect->top() == 32 && rect->left() == 100 && rect->right() == 189.5f);
    const auto anchor = table->GetScrollX();
    VERIFY(table->SetColumnWidth(10, 120) && table->GetScrollX() == anchor + 20);
    const auto prior = reads;
    VERIFY(data->Refresh(400));
    draw();
    VERIFY(reads == prior);
    VERIFY(data->Refresh(900003));
    draw();
    VERIFY(reads == prior + 4);
    std::array<RowId, 1> insert{2'000'000};
    VERIFY(data->Insert(2, insert) && table->GetScrollY() == 21'600'035.25);
    VERIFY(table->CellAt({12, 34}) == Cell{900000, 0});
    VERIFY(data->Erase(2) && table->GetScrollY() == 21'600'011.25);
    VERIFY(table->RevealCell({999999, 4095}));
    draw();
    VERIFY(table->GetCellBounds({999999, 4095}) && table->GetRealizedCellCount() <= 40);
    VERIFY(table->CellAt({308, 228}) == Cell{999999, 4095});
    auto offset = table->GetScrollY();
    table->ScrollTo(NAN, 0);
    VERIFY(table->GetScrollY() == offset);
    table->Layout({118, 240});
    VERIFY(!table->GetViewport().frozen_);
    table->Layout({320, 240}, YGDirectionRTL);
    table->ScrollTo(0, 0);
    draw();
    VERIFY(table->GetViewport().frozen_ == 1 && table->CellAt({319, 34}) == Cell{0, 0});
    VERIFY(table->GetCellBounds({0, 0})->left() == 220);
    VERIFY(table->SetColumns({}) && !table->CellAt({319, 34}));
    draw();
    VERIFY(table->GetRealizedCellCount() == 0);
}

// Exercise mixed fractional widths, clipping, RTL, and cross-axis scrollbar feedback
// with a deterministic sequence. Every exposed rectangle must round-trip through hit testing.
void CheckTableRoundTrips() {
    auto                           model = std::make_shared<DataModel>();
    auto                           view  = std::make_shared<TableView>();
    std::mt19937                   rng(612);
    std::vector<TableView::Column> columns;
    for (int i = 0; i < 91; ++i) {
        columns.push_back({"A", 44.f + (rng() % 601) * .25f});
    }
    VERIFY(model->ResetRange(1'000'000) && view->SetDataModel(model));
    VERIFY(view->SetColumns(columns));
    for (int i = 0; i < 400; ++i) {
        VERIFY(view->SetFrozenColumns(rng() % 7));
        VERIFY(view->SetHeaderHeight(i % 7 == 0 ? 0.f : 24.5f));
        VERIFY(view->SetRowHeight(18 + (rng() % 120) * .25f));
        view->Layout(
            {float(80 + rng() % 700), float(64 + rng() % 400)},
            i % 2 ? YGDirectionRTL : YGDirectionLTR);
        view->ScrollTo(double(rng() % 100000) * .125, double(rng() % 300000000) * .125);
        const auto v = view->GetViewport();
        VERIFY(v.first_column_ >= v.frozen_ && v.end_column_ <= columns.size());
        VERIFY(v.first_row_ <= v.end_row_ && v.end_row_ <= model->Count());
        for (auto r = v.first_row_; r < v.end_row_; ++r) {
            const auto check = [&](std::size_t c) {
                const Cell cell{*model->IdAt(r), c};
                const auto rect = view->GetCellBounds(cell);
                VERIFY(rect && !rect->isEmpty());
                VERIFY(view->CellAt({rect->centerX(), rect->centerY()}) == cell);
            };
            for (std::size_t c = 0; c < v.frozen_; ++c) {
                check(c);
            }
            for (auto c = v.first_column_; c < v.end_column_; ++c) {
                check(c);
            }
        }
    }
}

void CheckTableInput() {
    using Key = std::pair<RowId, std::size_t>;
    std::map<Key, std::string> values;
    int                        writes = 0;
    auto                       data   = std::make_shared<DataModel>(
        [&](RowId id, std::size_t c) {
            auto it = values.find({id, c});
            return it != values.end() ? it->second : std::to_string(id) + "-" + std::to_string(c);
        },
        [&](std::span<const DataModel::CellEdit> edits, std::string& error) {
            ++writes;
            for (auto& e : edits) {
                if (e.value_ == "invalid") {
                    error = "Check name";
                    return false;
                }
            }
            for (auto& e : edits) {
                values[{e.id_, e.column_}] = e.value_;
            }
            return true;
        });
    VERIFY(data->ResetRange(1'000'000));
    auto view = std::make_shared<TableView>();
    VERIFY(view->SetColumns({
        {  "Name", 100},
        {"Rating", 100},
        {  "Date", 100},
        { "Album", 100}
    }));
    VERIFY(view->SetFrozenColumns(1) && view->SetDataModel(data));
    VERIFY(view->SetAttribute("accessibility-label", "Files"));
    view->SetEditable(true);
    view->SetSortable(true);
    std::size_t sorts = 0, resizes = 0, rejects = 0;
    view->AddEventListener("sort-requested", [&](ViewEvent&) { ++sorts; });
    view->AddEventListener("column-resized", [&](ViewEvent&) { ++resizes; });
    view->AddEventListener("edit-rejected", [&](ViewEvent&) { ++rejects; });
    auto       window  = std::make_shared<TableWindow>();
    auto       host    = ElementHost::Attach(window, view);
    const auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(320, 240));
    VERIFY(host && surface);
    const auto draw = [&] { host->Draw(*surface->getCanvas(), window->GetMetrics()); };
    draw();
    const auto ptr = [&](Type t, float x, float y) { host->OnPointer({t, x, y}); };
    const auto key = [&](TextCommand cmd, bool extend = false) {
        return host->OnTextInput(MakeTextCommand(cmd, extend));
    };
    host->OnPointer({.type_ = Type::SCROLL, .x_ = 140, .y_ = 70, .scroll_x_ = 18, .scroll_y_ = 75});
    VERIFY(
        view->GetScrollY() == 75 && view->GetScrollX() == 18 &&
        view->CellAt({32, 50}) == Cell{2, 0});
    view->ScrollTo(0, 0);
    ptr(Type::DOWN, 314, 40);
    ptr(Type::MOVE, 314, 232);
    ptr(Type::UP, 314, 232);
    VERIFY(view->GetScrollY() > 33'000'000);
    ptr(Type::DOWN, 124, 234);
    ptr(Type::MOVE, 305, 234);
    ptr(Type::UP, 305, 234);
    VERIFY(view->GetScrollX() == 91);
    view->ScrollTo(0, 0);
    ptr(Type::DOWN, 52, 15);
    ptr(Type::UP, 52, 15);
    VERIFY(sorts == 1 && view->GetSort() == TableView::Sort{0, false});
    VERIFY(view->RequestSort(0) && view->GetSort()->descending_);
    ptr(Type::DOWN, 100, 18);
    ptr(Type::MOVE, 128, 18);
    ptr(Type::UP, 128, 18);
    VERIFY(resizes == 1 && view->GetColumns()[0].width_ == 128);
    ptr(Type::DOWN, 128, 18);
    ptr(Type::MOVE, 164, 18);
    ptr(Type::CANCEL, 164, 18);
    VERIFY(resizes == 1 && view->GetColumns()[0].width_ == 128);
    ptr(Type::DOWN, 15, 51);
    ptr(Type::MOVE, 154, 80);
    ptr(Type::UP, 154, 80);
    VERIFY(
        view->GetCurrentCell() == Cell{1, 1} && view->IsCellSelected({0, 0}) &&
        !view->IsCellSelected({1, 2}));
    VERIFY(view->CopySelection() == "0-0\t0-1\n1-0\t1-1");
    const auto focusPixels = [&] {
        surface->getCanvas()->clear(SK_ColorWHITE);
        draw();
        SkPixmap pixels;
        VERIFY(surface->peekPixels(&pixels));
        return std::string(static_cast<const char*>(pixels.addr()), pixels.computeByteSize());
    };
    const auto active = focusPixels();
    window->SendKeyboardFocus(false);
    VERIFY(active != focusPixels() && view->GetCurrentCell() == Cell{1, 1} &&
           view->IsCellSelected({0, 0}));
    window->SendKeyboardFocus(true);
    VERIFY(active == focusPixels());
    VERIFY(view->SetAttribute("column-widths", "128|104|96|100") && view->GetSort()->descending_);
    VERIFY(view->GetCurrentCell() == Cell{1, 1} && view->IsCellSelected({0, 0}));
    VERIFY(key(TextCommand::COPY) && window->copied == u"0-0\t0-1\n1-0\t1-1");
    VERIFY(key(TextCommand::DOWN, true) && view->GetCurrentCell() == Cell{2, 1});
    VERIFY(key(TextCommand::RIGHT, true) && view->IsCellSelected({0, 2}));
    VERIFY(
        key(TextCommand::SELECT_ALL) && data->Selection().Count() == 1'000'000 &&
        !view->CopySelection());
    VERIFY(view->SelectCell({0, 0}) && view->RevealCell({0, 0}));
    VERIFY(
        !view->Paste("a\tb\nc") && !view->Paste("\"unterminated") && !view->Paste("x\ty\tz\tr\tb"));
    VERIFY(!view->Paste(std::string_view("\xff", 1)) && writes == 0 && rejects == 4);
    VERIFY(
        !view->Paste("a\tb\ninvalid\tc") && writes == 1 && values.empty() &&
        view->GetEditError() == "Check name");
    VERIFY(view->Paste("\"a\tb\"\t\"β\"\"c\"\r\n\"a\nb\"\t\"\"\r\n"));
    VERIFY(
        writes == 2 && values.size() == 4 && values[{0, 1}] == "β\"c" && values[{1, 0}] == "a\nb");
    VERIFY(view->SelectCell({1, 1}, true));
    VERIFY(view->CopySelection() == "\"a\tb\"\t\"β\"\"c\"\n\"a\nb\"\t\"\"");
    VERIFY(view->SelectCell({3, 0}) && key(TextCommand::PASTE) && window->pending);
    VERIFY(view->SelectCell({4, 0}));
    window->pending(u"stale");
    VERIFY(writes == 2 && key(TextCommand::PASTE));
    window->pending(u"新名称");
    VERIFY(writes == 3 && values[{4, 0}] == "新名称");
    VERIFY(key(TextCommand::PASTE) && data->Refresh(0));
    window->pending(u"expired");
    VERIFY(writes == 3);
    VERIFY(host->OnKeyInput({.symbol_ = 0xff56, .pressed_ = true, .shift_ = true}));
    VERIFY(data->Selection().Count() > 1 && view->GetScrollY() > 0);
    VERIFY(host->OnKeyInput({.symbol_ = 0xff55, .pressed_ = true}));
    VERIFY(view->GetCurrentCell() == Cell{4, 0} && view->RevealCell({4, 0}));
    view->ScrollTo(0, 0);
    VERIFY(key(TextCommand::ENTER) && view->IsEditing());
    draw();
    auto editor = std::dynamic_pointer_cast<TextField>(host->GetFocusedElement());
    VERIFY(editor && editor->GetText() == "新名称" && editor->GetBounds().height() == 34);
    VERIFY(editor->SetText("Draft") && data->Refresh(91));
    view->ScrollTo(0, 1800);
    draw();
    VERIFY(view->IsEditing() && !editor->IsVisible() && values[{4, 0}] == "新名称");
    VERIFY(view->BeginEdit());
    draw();
    VERIFY(
        editor->IsVisible() && editor->GetText() == "Draft" && host->GetFocusedElement() == editor);
    VERIFY(view->SetHeight(40));
    draw();
    VERIFY(view->IsEditing() && !editor->IsVisible());
    VERIFY(view->SetHeight(240));
    draw();
    VERIFY(view->BeginEdit() && editor->GetText() == "Draft");
    VERIFY(editor->SetText("invalid") && key(TextCommand::ENTER));
    VERIFY(view->IsEditing() && view->GetEditError() == "Check name" && values[{4, 0}] == "新名称");
    VERIFY(editor->SetText("Updated") && key(TextCommand::ENTER));
    VERIFY(!view->IsEditing() && view->GetEditError().empty() && values[{4, 0}] == "Updated");
    VERIFY(host->GetFocusedElement() == view);
    VERIFY(host->OnKeyInput({.symbol_ = 0xffbf, .pressed_ = true}) && view->IsEditing());
    VERIFY(editor->SetText("Cancel") && key(TextCommand::ESCAPE) && values[{4, 0}] == "Updated");
    draw();
    auto node = window->GetAccessibilityNode(*view);
    VERIFY(node && node->list_ && node->list_->count_ == 1'000'000);
    const AccessibilityRowId item{node->list_->generation_, 999999};
    auto                     row = window->GetAccessibilityRow(*view, item);
    VERIFY(row && row->name_ == "Name · 999999-0");
    VERIFY(
        window->PerformAccessibilityRowAction(*view, item, AccessibilityAction::SCROLL_TO_VISIBLE));
    VERIFY(view->GetCellBounds({999999, 0}));
    VERIFY(data->Erase(0) && !window->GetAccessibilityRow(*view, item));
    const auto                oldWrites = writes;
    std::string               diagnostic;
    const DataModel::CellEdit missing{0, 0, "invalid"};
    VERIFY(
        !data->EditCells(std::span(&missing, 1), diagnostic) && !diagnostic.empty() &&
        writes == oldWrites);
    VERIFY(!view->Paste(std::string_view("a\0b", 3)));
    VERIFY(view->SelectCell({999999, 0}) && !view->Paste("a\nb"));
    VERIFY(view->BeginEdit() && data->Erase(data->Count() - 1) && !view->IsEditing());
    VERIFY(view->SetDataModel(nullptr) && !view->GetCurrentCell() && !view->BeginEdit());
    draw();
}
}
#endif

void CheckUITable() {
#if !defined(XOS_UI_DISABLE_VIEW_TABLE_VIEW)
    CheckTableGeometry();
    CheckTableRoundTrips();
    CheckTableInput();
    std::puts(
        "PASS 1M x 4096 virtual table, freeze, resize, sort, selection, edit, clipboard and "
        "accessible rows");
#endif
}
