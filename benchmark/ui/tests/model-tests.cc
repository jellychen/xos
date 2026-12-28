/** Shared model, command and local transfer contracts, exercised without a native desktop. */
#include "ui/ui.h"
#include "ui/view/views.h"
#include "include/core/SkSurface.h"

#include <array>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <numeric>
#include <random>
#include <set>

namespace {
using namespace XOS::UI;

void Check(bool success, int line) {
    if (!success) {
        std::fprintf(stderr, "Shared model check failed at line %d\n", line);
        std::abort();
    }
}

#define VERIFY(...) Check(static_cast<bool>((__VA_ARGS__)), __LINE__)

void CheckRows() {
    auto                       data     = std::make_shared<DataModel>();
    auto&                      selected = data->Selection();
    auto                       history  = std::make_shared<CommandHistory>(2);
    constexpr auto             max      = std::numeric_limits<RowId>::max();
    const std::array<RowId, 6> ids{max, max - 1, 8, 0, 1, 2};
    VERIFY(data->Reset(ids) && !data->ResetRange(2, max));
    VERIFY(data->IdAt(0) == max && data->IndexOf(0) == 3 && !data->IndexOf(3));
    VERIFY(!data->Insert(0, ids) && !data->Erase(5, 2) && !data->Move(0, 1, 7));
    const auto  revision = data->Revision();
    int         calls    = 0;
    Observation discarded;
    auto        observer = data->Observe([&](const DataModel::Change& c) {
        ++calls;
        discarded.Reset();
        VERIFY(!selected.Clear() && !data->Refresh(0) && c.PreviousId(0).has_value());
    });
    discarded            = data->Observe([](const auto&) { VERIFY(false); });
    VERIFY(selected.SelectRange(max, 1) && selected.Count() == 5 && !selected.Contains(2));
    VERIFY(selected.SelectRange(max, 1) && calls == 1 && data->Revision() == revision);
    VERIFY(!selected.Select(404) && !selected.Set(std::array<RowId, 2>{1, 404}));
    std::vector<RowId> visited;
    VERIFY(selected.Visit([&](auto id) {
        visited.push_back(id);
        VERIFY(!data->Erase(0));
        return true;
    }));
    VERIFY(visited == std::vector<RowId>(ids.begin(), ids.end() - 1));
    VERIFY(selected.Toggle(max) && selected.Toggle(0) && selected.Count() == 3);
    VERIFY(data->Move(2, 2, 6, history.get()) && data->IndexOf(8) == 4 && selected.Contains(8));
    VERIFY(data->Move(4, 1, 0, history.get()) && data->IdAt(0) == 8);
    VERIFY(history->Undo() && history->Undo() && !history->CanUndo() && data->IdAt(0) == max);
    VERIFY(history->Redo() && data->IndexOf(8) == 4);
    const auto     original = data->IdAt(1);
    CommandHistory multiple;
    VERIFY(data->Move(1, 3, 6, &multiple) && data->IdAt(3) == original);
    VERIFY(multiple.Undo() && data->IdAt(1) == original);
    VERIFY(data->Move(1, 3, 0, &multiple) && data->IdAt(0) == original && !multiple.CanRedo());
    VERIFY(multiple.Undo() && data->IdAt(1) == original);
    VERIFY(data->Erase(4) && !selected.Contains(8) && !history->Undo() && !history->Redo());
    const auto first  = data->BeginRequest();
    const auto latest = data->BeginRequest();
    VERIFY(!data->Apply(first, ids) && data->Apply(latest, ids) && !data->Apply(latest, ids));
    auto stale = data->BeginRequest();
    VERIFY(data->Refresh(1) && !data->Apply(stale, ids));
    auto request = data->BeginRequest();
    VERIFY(!data->Apply(request, std::array<RowId, 2>{2, 2}));
    VERIFY(selected.Select(0) && data->Apply(request, ids) && selected.Current() == 0);
    observer.Reset();
    VERIFY(data->ResetRange(1'000'000) && selected.SelectAll() && selected.Count() == 1'000'000);
    VERIFY(data->Move(750'000, 1, 7) && selected.Contains(750'000) && data->IdAt(7) == 750'000);
    VERIFY(data->Erase(0, 999'999) && selected.Count() == 1 && selected.Current() == 999'999);
    VERIFY(data->Erase(0) && !selected.Current() && !selected.Anchor());
}

// Compare compressed ranges and reverse runs against a simple, independent oracle.
void CheckEdits() {
    std::mt19937       rng(314159);
    auto               data = std::make_shared<DataModel>();
    std::vector<RowId> order(64);
    std::iota(order.begin(), order.end(), RowId{0});
    std::set<RowId> selected;
    auto&           state = data->Selection();
    VERIFY(data->Reset(order));
    for (RowId step = 0; step < 1000; ++step) {
        const auto a = rng() % order.size();
        const auto b = rng() % order.size();
        switch (rng() % 6) {
        case 0:
            std::shuffle(order.begin(), order.end(), rng);
            VERIFY(data->Reset(order));
            break;
        case 1:
            VERIFY(state.SelectRange(order[a], order[b]));
            selected =
                std::set<RowId>(order.begin() + std::min(a, b), order.begin() + std::max(a, b) + 1);
            break;
        case 2:
            VERIFY(state.Toggle(order[a]));
            if (!selected.erase(order[a])) {
                selected.insert(order[a]);
            }
            break;
        case 3: {
            auto value = order[a];
            VERIFY(data->Move(a, 1, b));
            order.erase(order.begin() + a);
            order.insert(order.begin() + (b > a ? b - 1 : b), value);
            break;
        }
        case 4:
            VERIFY(data->Erase(a));
            selected.erase(order[a]);
            order.erase(order.begin() + a);
            VERIFY(data->Insert(b, std::array<RowId, 1>{step + 100}));
            order.insert(order.begin() + b, step + 100);
            break;
        case 5:
            std::reverse(order.begin(), order.end());
            VERIFY(data->Reset(order));
            break;
        }
        VERIFY(state.Count() == selected.size() && data->Count() == order.size());
        std::vector<RowId> expected;
        for (std::size_t i = 0; i < order.size(); ++i) {
            VERIFY(data->IdAt(i) == order[i] && data->IndexOf(order[i]) == i);
            if (selected.contains(order[i])) {
                expected.push_back(order[i]);
            }
        }
        std::vector<RowId> seen;
        VERIFY(state.Visit([&](RowId id) {
            seen.push_back(id);
            return true;
        }));
        VERIFY(expected == seen);
    }
}

class ModelWindow final : public Window {
public:

    ModelWindow() : Window({.render_mode_ = RenderMode::CPU}) {
        SetNativeAppearance({.reduced_motion_ = true});
        SetNativeKeyboardFocus(true);
    }

    std::optional<SkRect> rect_;
    SurfaceDragHandler    native_;
    bool                  use_native_ = false;

    std::optional<SkRect> GetDesktopClientBounds() const override {
        return rect_;
    }

    bool BeginSurfaceDrag(Window*, SkPoint, SurfaceDragHandler handler) override {
        if (!use_native_) {
            return false;
        }
        native_ = std::move(handler);
        return true;
    }

    void SetNativeTitle(std::string_view) override {
    }

    WindowMetrics GetNativeMetrics() const noexcept override {
        return {320, 240, 1, 0};
    }

    bool Present(const SkPixmap&) override {
        return true;
    }

    void DestroyNative() noexcept override {
    }
};

void CheckDrag() {
    auto a = std::make_shared<ModelWindow>(), b = std::make_shared<ModelWindow>();
    a->rect_          = SkRect::MakeXYWH(80, 100, 640, 480);
    b->rect_          = SkRect::MakeXYWH(720, 100, 320, 240);
    auto       source = std::make_shared<Element>(), target = std::make_shared<Element>();
    auto       left = ElementHost::Attach(a, source), right = ElementHost::Attach(b, target);
    const auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(320, 240));
    VERIFY(left && right && surface);
    left->Draw(*surface->getCanvas(), a->GetMetrics());
    right->Draw(*surface->getCanvas(), b->GetMetrics());
    auto                   drag    = std::make_shared<DragDrop>();
    int                    dropped = 0, cleared = 0;
    std::optional<SkPoint> preview;
    auto                   receiver = drag->Register(
        *target,
        {[](const std::any& value, SkPoint) { return std::any_cast<int>(&value) != nullptr; },
         [&](std::optional<SkPoint> p) {
             preview = p;
             if (!p) {
                 ++cleared;
             }
         },
         [&](const std::any& value, SkPoint p) {
             VERIFY(p.x() == 60 && p.y() == 80);
             dropped += std::any_cast<int>(value);
             return true;
         }});
    VERIFY(receiver && drag->Begin(*source, {20, 30}, 1));
    VERIFY(drag->Update({350, 40}) && preview && preview->x() == 60 && preview->y() == 80);
    VERIFY(drag->Cancel() && !preview && cleared == 1 && !drag->Drop({350, 40}));
    VERIFY(drag->Begin(*source, {20, 30}, 1) && drag->Drop({350, 40}) && dropped == 1);
    VERIFY(drag->Begin(*source, {20, 30}, 2.0) && !drag->Drop({350, 40}) && !drag->IsActive());
    VERIFY(drag->Begin(*source, {20, 30}, 2) && drag->Update({350, 40}));
    target->SetVisible(false);
    VERIFY(!drag->Drop({350, 40}) && !preview && dropped == 1);
    target->SetVisible(true);
    right->Draw(*surface->getCanvas(), b->GetMetrics());
    VERIFY(drag->Begin(*source, {20, 30}, 1) && drag->Update({350, 40}));
    right.reset();
    VERIFY(!drag->Drop({350, 40}) && !preview && dropped == 1);
    right = ElementHost::Attach(b, target);
    VERIFY(right);
    right->Draw(*surface->getCanvas(), b->GetMetrics());
    a->rect_.reset();
    a->use_native_ = true;
    VERIFY(drag->Begin(*source, {20, 30}, 3) && drag->IsNative() && a->native_);
    auto old = a->native_;
    old(Window::SurfaceDragPhase::PREVIEW, b, {60, 80});
    VERIFY(preview);
    old(Window::SurfaceDragPhase::CANCEL, {}, {});
    VERIFY(!preview && !drag->IsActive());
    VERIFY(drag->Begin(*source, {20, 30}, 4));
    old(Window::SurfaceDragPhase::DROP, b, {60, 80});
    VERIFY(drag->IsActive() && dropped == 1);
    a->native_(Window::SurfaceDragPhase::DROP, b, {60, 80});
    VERIFY(dropped == 5 && !drag->IsActive());
    receiver.Reset();
    VERIFY(drag->Begin(*source, {20, 30}, 1));
    a->native_(Window::SurfaceDragPhase::DROP, b, {60, 80});
    VERIFY(dropped == 5 && !drag->IsActive());
}

#if !defined(XOS_UI_DISABLE_VIEW_BUTTON) && !defined(XOS_UI_DISABLE_VIEW_TEXT_FIELD)
void CheckCommands() {
    std::shared_ptr<Command> command;
    int                      called = 0;
    command                         = std::make_shared<Command>("Export", [&] {
        ++called;
        VERIFY(!command->Invoke());
    });
    auto scope                      = std::make_shared<Bindings>();
    VERIFY(scope->AddCommand("export", command, Shortcut{'E'}));
    VERIFY(!scope->AddCommand("another", command, Shortcut{'e'}));
    VERIFY(!scope->AddCommand("export", command) && !scope->AddCommand("", command));
    std::string         error;
    const LayoutOptions options{.bindings_ = scope};
    auto                root = std::dynamic_pointer_cast<ElementGroup>(BuildLayoutXml(
        R"xml(
        <Flex><Button id="send" bind-command="export" height="36"/>
        <TextField id="editor" height="34"/><Button id="menu" text="More" height="32"/></Flex>)xml",
        options,
        error));
    VERIFY(root);
    auto button = std::dynamic_pointer_cast<Button>(root->FindViewById("send"));
    auto coded  = std::dynamic_pointer_cast<Button>(
        BuildLayout(Builder::Button().Command("export"), options, error));
    VERIFY(button && coded && button->GetCommand() == coded->GetCommand());
    VERIFY(
        !BuildLayoutXml("<Button bind-command='missing'/>", options, error) &&
        error.find("bind-command") != std::string::npos &&
        error.find("missing") != std::string::npos);
    VERIFY(!BuildLayoutXml("<Flex bind-command='export'/>", options, error));
    auto       window  = std::make_shared<ModelWindow>();
    auto       host    = ElementHost::Attach(window, root);
    const auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(320, 240));
    VERIFY(host && surface);
    host->SetBindings(scope);
    host->Draw(*surface->getCanvas(), window->GetMetrics());
    command->SetTitle("Save");
    command->SetChecked(true);
    VERIFY(button->GetText() == "Save" && coded->GetStates().Has(ElementState::CHECKED));
    KeyEvent key{.symbol_ = 'E', .pressed_ = true};
#if defined(__APPLE__)
    key.super_ = true;
#else
    key.control_ = true;
#endif
    VERIFY(host->OnKeyInput(key) && called == 1);
    VERIFY(button->RequestFocus() && host->OnTextInput(MakeTextCommand(TextCommand::ACTIVATE)));
    VERIFY(called == 2);
    VERIFY(root->FindViewById("editor")->RequestFocus());
    host->OnKeyInput(key);
    VERIFY(called == 2);
#if !defined(XOS_UI_DISABLE_VIEW_MENU_WINDOW)
    auto item = MenuItem::FromCommand(command);
    VERIFY(item.enabled_ && item.checked_ && item.text_ == "Save");
    item.on_select_();
    VERIFY(called == 3);
    VERIFY(button->RequestFocus());
    VERIFY(
        MenuWindow::Open(
            *button,
            {
                item, {.text_ = "Other", .on_select_ = [&] { called += 10; }}
    }));
    host->Draw(*surface->getCanvas(), window->GetMetrics());
    command->SetEnabled(false);
    VERIFY(!Popup::IsOpen(*button) && called == 3);
    command->SetEnabled(true);
    auto anchor = root->FindViewById("menu");
    VERIFY(anchor && anchor->RequestFocus());
    VERIFY(
        MenuWindow::Open(
            *anchor,
            {
                item, {.text_ = "Other", .on_select_ = [&] { called += 10; }}
    }));
    host->Draw(*surface->getCanvas(), window->GetMetrics());
    command->SetEnabled(false);
    VERIFY(Popup::IsOpen(*anchor));
    VERIFY(host->OnTextInput(MakeTextCommand(TextCommand::DOWN)));
    VERIFY(host->OnTextInput(MakeTextCommand(TextCommand::ENTER)));
    VERIFY(called == 13 && !Popup::IsOpen(*anchor));
    command->SetEnabled(true);
#endif
    const auto count = called;
    command->SetEnabled(false);
    VERIFY(!button->IsEnabled() && !coded->IsEnabled() && !scope->HandleKey(key));
#if !defined(XOS_UI_DISABLE_VIEW_MENU_WINDOW)
    item.on_select_();
#endif
    VERIFY(!command->Invoke() && called == count);
}
#endif

#if !defined(XOS_UI_DISABLE_VIEW_LIST_VIEW) && !defined(XOS_UI_DISABLE_VIEW_LABEL)
void CheckLists() {
    std::size_t reads = 0;
    auto        data  = std::make_shared<DataModel>([&](RowId id, std::size_t) {
        ++reads;
        return std::to_string(id);
    });
    VERIFY(data->ResetRange(1'000'000, 1));
    auto scope   = std::make_shared<Bindings>();
    auto history = std::make_shared<CommandHistory>();
    auto drag    = std::make_shared<DragDrop>(history);
    VERIFY(scope->AddModel("docs", data) && scope->AddDragGroup("reorder", drag));
    const LayoutOptions options{.bindings_ = scope};
    std::string         error;
    auto                list  = std::dynamic_pointer_cast<ListView>(BuildLayoutXml(
        "<ListView bind-drag='reorder' bind-model='docs' row-height='24' multi-select='true'/>",
        options,
        error));
    auto                other = std::dynamic_pointer_cast<ListView>(BuildLayout(
        Builder::ListView("docs").DragGroup("reorder").Attr("row-height", "24"), options, error));
    VERIFY(list && other && other->GetDataModel() == data && list->GetDataModel() == data);
    VERIFY(!BuildLayoutXml("<ListView bind-drag='reorder'/>", options, error));
    auto       window  = std::make_shared<ModelWindow>();
    auto       host    = ElementHost::Attach(window, list);
    const auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(320, 240));
    VERIFY(host && surface);
    const auto draw = [&] { host->Draw(*surface->getCanvas(), window->GetMetrics()); };
    draw();
    VERIFY(reads <= 16 && list->GetRealizedCount() <= 12 && list->RowAt({10, 28}) == 1);
    const auto initial  = reads;
    auto&      selected = data->Selection();
    VERIFY(selected.Select(2) && list->GetRealizedRow(1)->GetStates().Has(ElementState::SELECTED));
    VERIFY(list->SetAttribute("row-text-color", "#303030") && reads == initial);
    VERIFY(selected.SelectAll() && selected.Count() == 1'000'000 && reads == initial);
    VERIFY(data->Refresh(800'000, 100'000) && reads == initial);
    VERIFY(data->Refresh(3) && reads == initial + 1);
    list->ScrollTo(24. * 400'000 + 3);
    VERIFY(
        data->Insert(0, std::array<RowId, 1>{0}) && list->GetScrollOffset() == 24. * 400'001 + 3);
    VERIFY(data->Erase(0) && list->GetScrollOffset() == 24. * 400'000 + 3);
    VERIFY(list->GetRealizedCount() <= 15 && reads <= 100);
    list->ScrollTo(0);
    draw();
#if !defined(XOS_UI_DISABLE_VIEW_TREE_VIEW)
    auto tree = std::dynamic_pointer_cast<TreeView>(
        BuildLayoutXml("<TreeView bind-selection='docs' multi-select='true'/>", options, error));
    const std::array nodes{
        TreeNode{1, 0},
        TreeNode{2, 0},
        TreeNode{3, 0},
        TreeNode{4, 0, false, false}
    };
    VERIFY(tree && tree->SetNodes(nodes) && tree->GetSelectedCount() == 3);
    VERIFY(tree->Select(2) && selected.Current() == 2 && selected.Count() == 1);
    VERIFY(selected.Select(3) && tree->GetSelection() == 3);
    VERIFY(tree->ToggleSelection(1) && selected.Current() == 1 && selected.Contains(3));
    VERIFY(tree->SetNodes(nodes) && selected.Current() == 1 && tree->GetSelectedCount() == 2);
#endif
    const auto point = [&](PointerEvent::Type type, float y) { host->OnPointer({type, 12, y}); };
    using Type       = PointerEvent::Type;
    point(Type::DOWN, 36);
    VERIFY(selected.Current() == 2 && selected.Count() == 1);
    point(Type::MOVE, 92);
    VERIFY(drag->IsActive());
    VERIFY(host->OnTextInput(MakeTextCommand(TextCommand::ESCAPE)));
    VERIFY(!drag->IsActive() && !history->CanUndo());
    point(Type::UP, 92);
    point(Type::DOWN, 36);
    point(Type::MOVE, 92);
    draw();
    point(Type::UP, 92);
    VERIFY(!drag->IsActive() && data->IndexOf(2) == 3 && selected.Current() == 2);
    VERIFY(history->Undo() && data->IndexOf(2) == 1 && history->Redo() && data->IndexOf(2) == 3);
    VERIFY(host->OnTextInput(MakeTextCommand(TextCommand::DOWN, true)));
    VERIFY(selected.Count() == 2 && selected.Contains(2) && selected.Contains(5));
    VERIFY(host->OnTextInput(MakeTextCommand(TextCommand::END)) && selected.Current() == 1'000'000);
    VERIFY(list->GetRealizedRow(999'999) && !list->GetRealizedRow(1));
    VERIFY(host->OnTextInput(MakeTextCommand(TextCommand::HOME)));
    draw();
    point(Type::DOWN, 36);
    point(Type::MOVE, 92);
    VERIFY(drag->IsActive() && data->Refresh(0));
    VERIFY(!drag->IsActive());
    const auto rev = data->Revision();
    point(Type::UP, 92);
    VERIFY(data->Revision() == rev);
    // Use the C++ and XML lists as separate windows on the same desktop.
    window->rect_      = SkRect::MakeXYWH(0, 0, 640, 480);
    auto destination   = std::make_shared<ModelWindow>();
    destination->rect_ = SkRect::MakeXYWH(640, 0, 320, 240);
    auto receiver      = ElementHost::Attach(destination, other);
    VERIFY(receiver);
    receiver->Draw(*surface->getCanvas(), destination->GetMetrics());
    const auto id = data->IdAt(1);
    point(Type::DOWN, 36);
    host->OnPointer({Type::MOVE, 344, 46});
    VERIFY(drag->IsActive());
    receiver->Draw(*surface->getCanvas(), destination->GetMetrics());
    host->OnPointer({Type::UP, 344, 46});
    VERIFY(!drag->IsActive() && data->IdAt(3) == id && selected.Current() == id);
    VERIFY(other->GetRealizedRow(3)->GetStates().Has(ElementState::SELECTED));
    VERIFY(history->Undo() && data->IdAt(1) == id);
    VERIFY(list->SetDataModel({}) && !list->GetDataModel() && !list->GetRealizedCount());
    VERIFY(data->ResetRange(0) && list->SetDataModel(data) && data->ResetRange(6));
    draw();
    VERIFY(list->GetRealizedCount() == 6);
    std::printf(
        "Shared model: 1,000,000 rows, %zu initial text reads, %zu after all interactions.\n",
        initial,
        reads);
}
#endif
}

void CheckUIModels() {
    CheckRows();
    CheckEdits();
    CheckDrag();
#if !defined(XOS_UI_DISABLE_VIEW_BUTTON) && !defined(XOS_UI_DISABLE_VIEW_TEXT_FIELD)
    CheckCommands();
#endif
#if !defined(XOS_UI_DISABLE_VIEW_LIST_VIEW) && !defined(XOS_UI_DISABLE_VIEW_LABEL)
    CheckLists();
#endif
}
