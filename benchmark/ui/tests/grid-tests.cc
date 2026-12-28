/** Virtual grid, runtime density, keyboard and accessible tile regression coverage. */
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

#if !defined(XOS_UI_DISABLE_VIEW_GRID_VIEW)
namespace {
using namespace XOS::UI;
using Type = PointerEvent::Type;

#define VERIFY(...)                                                                             \
    do {                                                                                        \
        if (!(__VA_ARGS__)) {                                                                   \
            std::fprintf(stderr, "Grid check failed at line %d: %s\n", __LINE__, #__VA_ARGS__); \
            std::abort();                                                                       \
        }                                                                                       \
    } while (false)

using XOS::UI::Tests::TableWindow;

void CheckGridModel() {
    auto        scope   = std::make_shared<Bindings>();
    std::size_t created = 0, bound = 0;
    auto        model =
        std::make_shared<DataModel>([](RowId id, std::size_t) { return std::to_string(id); });
    VERIFY(model->ResetRange(1'000'000) && scope->AddModel("assets", model));
    auto create = [&]() {
        ++created;
        return std::make_shared<Label>();
    };
    auto bind = [&](Element& item, std::size_t index) {
        ++bound;
        static_cast<Label&>(item).SetText(model->TextAt(index));
    };
    VERIFY(
        scope->AddItemTemplate("tile", create, bind) &&
        !scope->AddItemTemplate("tile", create, bind));
    const LayoutOptions options{.bindings_ = scope};
    std::string         error;
    auto                view = std::dynamic_pointer_cast<GridView>(BuildLayoutXml(
        "<GridView item-width='90' item-height='50' item-gap='8' columns='auto' "
        "item-template='tile' bind-model='assets' multi-select='true'/>",
        options,
        error));
    if (!view) {
        std::fprintf(stderr, "%s\n", error.c_str());
    }
    auto code = std::dynamic_pointer_cast<GridView>(BuildLayout(
        Builder::GridView("assets")
            .ItemTemplate("tile")
            .Attr("item-width", "90")
            .Attr("item-height", "50")
            .Attr("columns", "auto")
            .Attr("item-gap", "8")
            .Attr("multi-select", "true"),
        options,
        error));
    VERIFY(view && code && code->GetDataModel() == model);
    VERIFY(
        !BuildLayoutXml("<GridView item-template='tile'/>", options, error) &&
        error.find("item-template") != std::string::npos);
    VERIFY(
        !BuildLayoutXml("<GridView item-template='bad' bind-model='assets'/>", options, error) &&
        error.find("bad") != std::string::npos);
    VERIFY(!BuildLayoutXml("<GridView columns='0'/>", options, error));
    const auto render = [](GridView& grid) {
        auto image = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(320, 240));
        image->getCanvas()->clear(0xff111111);
        grid.ScrollToIndex(800000);
        grid.Layout({320, 240});
        grid.Paint(*image->getCanvas());
        SkPixmap pixels;
        VERIFY(image->peekPixels(&pixels));
        return std::string(static_cast<const char*>(pixels.addr()), pixels.computeByteSize());
    };
    VERIFY(render(*view) == render(*code));
    VERIFY(
        view->GetColumnCount() == 3 && view->GetViewport().first_ == 799998 &&
        view->GetViewport().end_ == 800013);
    VERIFY(created <= 42 && bound <= 42 && view->GetRealizedCount() <= 21);
    const auto initial = bound;
    VERIFY(!view->SetItemSize(NAN, 20) && !view->SetColumns(1025) && !view->SetItemGap(-1));
    VERIFY(!view->SetAttribute("columns", "1.5") && !view->SetAttribute("item-gap", "nan"));
    VERIFY(!view->SetMeasuredItems(5, 12, create, bind));
    for (int i = 0; i < 100; ++i) {
        VERIFY(view->SetItemGap(8) && view->SetItemSize(90, 50) && view->SetColumns(0));
        view->Layout({320, 240});
    }
    VERIFY(bound == initial);
    for (int i = 0; i < 60; ++i) {
        view->Layout({i % 2 ? 320.f : 475.f, 240});
        VERIFY(!view->GetItemBounds(800000).isEmpty());
    }
    VERIFY(view->GetViewport().first_ == 799998 && view->GetScrollOffset() == 266666. * 58);
    VERIFY(model->Erase(0, 6) && view->GetViewport().first_ == 799992);
    const RowId add[] = {1000001, 1000002, 1000003};
    VERIFY(model->Insert(0, add) && view->GetViewport().first_ == 799995);
    VERIFY(view->RevealItem(999999) && !view->RevealItem(1000090));
    const auto bounds = view->GetItemBounds(model->Count() - 1);
    VERIFY(!bounds.isEmpty() && bounds.bottom() == 240 && !view->ItemAt({210, 235}));
    VERIFY(view->GetRealizedCount() <= 21 && created < 70);
}

void CheckRuntimeGridScale() {
    auto view = std::make_shared<GridView>();
    auto data =
        std::make_shared<DataModel>([](RowId id, std::size_t) { return std::to_string(id); });
    VERIFY(
        data->ResetRange(1'000'000) && view->SetDataModel(data) && view->SetItemSize(90, 43) &&
        view->SetItemGap(7) && view->SetAttribute("multi-select", "true"));
    auto       window = std::make_shared<TableWindow>();
    const auto host   = ElementHost::Attach(window, view);
    VERIFY(host);
    const auto draw = [&](WindowMetrics metrics) {
        auto image = SkSurfaces::Raster(
            SkImageInfo::MakeN32Premul(metrics.pixel_width_, metrics.pixel_height_));
        image->getCanvas()->scale(metrics.GetPixelScaleX(), metrics.GetPixelScaleY());
        host->Draw(*image->getCanvas(), metrics);
    };
    draw({320, 240, 1});
    VERIFY(
        view->ItemAt({1, 3}) == 0 && !view->ItemAt({100, 4}) && !view->ItemAt({2, 45}) &&
        !view->ItemAt({319, 3}) && !view->ItemAt({NAN, 0}));
    host->OnPointer({Type::DOWN, 125, 10});
    host->OnPointer({Type::UP, 125, 10});
    auto key = [&](TextCommand cmd, bool extend = false) {
        return host->OnTextInput(MakeTextCommand(cmd, extend));
    };
    VERIFY(
        data->Selection().Current() == 1 && key(TextCommand::DOWN) &&
        data->Selection().Current() == 4);
    VERIFY(
        key(TextCommand::RIGHT, true) && data->Selection().Count() == 2 && key(TextCommand::LEFT));
    VERIFY(
        key(TextCommand::END) && data->Selection().Current() == 999999 &&
        !view->GetItemBounds(999999).isEmpty());
    auto node = window->GetAccessibilityNode(*view);
    VERIFY(node && node->list_ && node->list_->count_ == 1'000'000);
    AccessibilityRowId item{node->list_->generation_, 800000};
    VERIFY(
        window->PerformAccessibilityRowAction(*view, item, AccessibilityAction::SCROLL_TO_VISIBLE));
    VERIFY(data->Selection().Select(800000));
    view->ScrollToIndex(800000);
    for (const auto metrics : {
             WindowMetrics{400, 300, 1.25f},
             WindowMetrics{480, 360, 1.5f},
             WindowMetrics{480, 360, 2},
             WindowMetrics{700, 360, 1.75f},
             WindowMetrics{402, 302, 1.25f, 0, 321, 241},
             WindowMetrics{320, 240, 1}
    }) {
        draw(metrics);
        const auto viewport = view->GetViewport();
        VERIFY(
            viewport.first_ <= 800000 && viewport.end_ > 800000 &&
            data->Selection().Current() == 800000);
        VERIFY(view->GetRealizedCount() <= viewport.end_ - viewport.first_ + 2 * viewport.columns_);
        auto accessible = window->GetAccessibilityNode(*view);
        VERIFY(
            accessible && accessible->list_ &&
            accessible->list_->visible_begin_ == viewport.first_ &&
            accessible->list_->visible_end_ == viewport.end_);
        for (auto index = viewport.first_; index < viewport.end_; ++index) {
            const auto rect = view->GetItemBounds(index);
            VERIFY(!rect.isEmpty() && view->ItemAt({rect.centerX(), rect.centerY()}) == index);
            const auto px = rect.left() * metrics.GetPixelScaleX();
            const auto py = rect.top() * metrics.GetPixelScaleY();
            VERIFY(std::abs(px - std::round(px)) < .001 && std::abs(py - std::round(py)) < .001);
            auto child = view->GetRealizedRow(index);
            VERIFY(child && std::abs(child->GetBounds().width() - rect.width()) < .01);
        }
        VERIFY(window->GetAccessibilityRow(*view, item)->bounds_ == view->GetItemBounds(800000));
    }
    VERIFY(view->GetViewport().first_ == 799998);
    VERIFY(key(TextCommand::UP) && data->Selection().Current() == 799997);
    VERIFY(view->SetColumns(3) && view->RevealItem(800008));
    draw({320, 240, 2});
    auto compact = view->GetItemBounds(800008);
    VERIFY(!compact.isEmpty() && compact.bottom() <= 120 && compact.height() == 43);
    draw({320, 240, 1});
    VERIFY(key(TextCommand::SELECT_ALL) && data->Selection().Count() == 1'000'000);
    VERIFY(view->GetRealizedCount() < 32);
}

void CheckGridReorder() {
    auto view    = std::make_shared<GridView>();
    auto data    = std::make_shared<DataModel>();
    auto history = std::make_shared<CommandHistory>();
    auto drag    = std::make_shared<DragDrop>(history);
    VERIFY(
        data->ResetRange(1000) && view->SetColumns(3) && view->SetItemSize(90, 50) &&
        view->SetDataModel(data) && view->SetDragDrop(drag));
    const auto window  = std::make_shared<TableWindow>();
    const auto host    = ElementHost::Attach(window, view);
    const auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(320, 240));
    VERIFY(host && surface);
    const auto draw = [&] { host->Draw(*surface->getCanvas(), window->GetMetrics()); };
    draw();
    host->OnPointer({Type::DOWN, 30, 20});
    host->OnPointer({Type::MOVE, 195, 20});
    VERIFY(drag->IsActive());
    draw();
    host->OnPointer({Type::UP, 195, 20});
    VERIFY(!drag->IsActive() && data->IndexOf(0) == 1 && data->Selection().Current() == 0);
    VERIFY(history->Undo() && data->IndexOf(0) == 0);
    host->OnPointer({Type::DOWN, 30, 20});
    host->OnPointer({Type::MOVE, 185, 70});
    VERIFY(drag->IsActive() && host->OnTextInput(MakeTextCommand(TextCommand::ESCAPE)));
    host->OnPointer({Type::UP, 185, 70});
    VERIFY(!drag->IsActive() && data->IndexOf(0) == 0);
}

void CheckGridBoundary() {
    auto grid = std::make_shared<GridView>();
    auto data = std::make_shared<DataModel>();
    VERIFY(
        data->ResetRange(1'000'000) && grid->SetDataModel(data) && grid->SetItemSize(90, 40) &&
        grid->SetItemGap(0) && grid->SetColumns(3));
    grid->Layout({320, 240});
    grid->ScrollTo(12'000'000.5);
    const auto first = grid->GetViewport().first_;
    const auto a     = grid->GetItemBounds(first);
    const auto b     = grid->GetItemBounds(first + 3);
    VERIFY(
        a.bottom() == 39 && a.bottom() == b.top() && grid->ItemAt({10, 38.95f}) == first &&
        grid->ItemAt({10, 39}) == first + 3);
    grid->ScrollTo(12'000'039.5);
    VERIFY(grid->GetViewport().first_ == first + 3 && grid->ItemAt({10, 0}) == first + 3);
}

void CheckGridGeometry() {
    auto grid  = std::make_shared<GridView>();
    auto model = std::make_shared<DataModel>();
    VERIFY(model->ResetRange(37) && grid->SetDataModel(model));
    std::mt19937 random(73);
    for (int i = 0; i < 120; ++i) {
        float      width  = 64 + random() % 410;
        float      height = 64 + random() % 210;
        const auto rtl    = i % 2 == 0;
        VERIFY(
            grid->SetColumns(i % 7) && grid->SetItemGap(random() % 11) &&
            grid->SetItemSize(45 + random() % 32, 31 + random() % 60));
        grid->Layout({width, height}, rtl ? YGDirectionRTL : YGDirectionLTR);
        grid->ScrollTo(random() % 560);
        const auto viewport = grid->GetViewport();
        for (std::size_t j = 0; j < 37; ++j) {
            const auto cell = grid->GetItemBounds(j);
            VERIFY(cell.isEmpty() == (j < viewport.first_ || j >= viewport.end_));
            if (!cell.isEmpty()) {
                VERIFY(grid->ItemAt({cell.centerX(), cell.centerY()}) == j);
                if (j % viewport.columns_) {
                    VERIFY((cell.left() < grid->GetItemBounds(j - 1).left()) == rtl);
                }
            }
        }
    }
}
}
#endif

void CheckUIGrid() {
#if !defined(XOS_UI_DISABLE_VIEW_GRID_VIEW)
    CheckGridModel();
    CheckRuntimeGridScale();
    CheckGridGeometry();
    CheckGridBoundary();
    CheckGridReorder();
    std::puts(
        "PASS grid: 1M virtual items, runtime DPI, RTL, reflow, keyboard, accessible bounds and "
        "XML parity");
#endif
}
