/**
 * @file updates.cc
 * @brief Check property updates, layout isolation and event delivery on an in-memory tree.
 */
#include "ui/view/views.h"
#include "ui/ui.h"
#include "render-parity.h"
#include "ui/backend/window-options.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkShader.h"
#include "include/core/SkPath.h"
#include "include/core/SkImage.h"
#include "include/core/SkColorFilter.h"
#include "include/core/SkSurface.h"
#include <cstring>
#include <fstream>
#include <new>
#include <numbers>
#include <cmath>

#include <algorithm>
#include <array>
#include <numeric>
#include <random>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>

// Count ordinary C++ allocations on the benchmark thread, outside production code.
static thread_local std::size_t allocations;
void* operator new(std::size_t size) {
    ++allocations;
    if (void* memory = std::malloc(size ? size : 1)) return memory;
    throw std::bad_alloc();
}
void* operator new[](std::size_t size) { return ::operator new(size); }
void operator delete(void* p) noexcept { std::free(p); }
void operator delete[](void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }
void operator delete[](void* p, std::size_t) noexcept { std::free(p); }

namespace {
using namespace XOS::UI;
using namespace std::chrono_literals;

void Check(bool ok, int line) {
    if (!ok) {
        std::fprintf(stderr, "UI update check failed at line %d\n", line);
        std::abort();
    }
}
#define CHECK_UPDATE(expr) Check(static_cast<bool>(expr), __LINE__)

class LayoutProbe final : public Element {
public:
    void OnLayout() override { ++calls_; }
    int calls_ = 0;
};

// The timings are informational. Functional checks do not depend on host load.
template <class F>
void Measure(const char* name, int count, F operation) {
    std::array<double, 7> samples{};
    const auto startAllocations = allocations;
    for (auto& sample : samples) {
        const auto start = std::chrono::steady_clock::now();
        for (int i = 0; i < count; ++i) {
            operation(i);
        }
        sample = std::chrono::duration<double, std::nano>(
                     std::chrono::steady_clock::now() - start).count() / count;
    }
    std::sort(samples.begin(), samples.end());
    std::printf("%s %.1f ns/op  %zu new / %zu operations\n", name, samples[samples.size() / 2],
                allocations - startAllocations, count * samples.size());
}

void TestUpdates() {
    ElementGroup root;
    auto fixed = std::make_shared<ElementGroup>();
    auto leaf = std::make_shared<LayoutProbe>();
    auto active = std::make_shared<Element>();
    CHECK_UPDATE(root.AddChild(active) && root.AddChild(fixed) && fixed->AddChild(leaf));
    CHECK_UPDATE(active->SetLayout({{"width", "50%"}, {"height", "32"}}));
    CHECK_UPDATE(fixed->SetLayout({{"width", "120"}, {"height", "60"},
                                   {"padding-left", "10%"}, {"margin-right", "auto"},
                                   {"align-content", "center"}, {"box-sizing", "border-box"}}));
    root.Layout({320, 240});
    CHECK_UPDATE(active->GetBounds().width() == 160 && leaf->GetBounds().left() == 32);
    CHECK_UPDATE(!active->SetLayout({{"height", "42"}, {"gap", "-10%"}}));
    CHECK_UPDATE(!active->SetWidth(NAN) && !active->SetHeight(-1));
    CHECK_UPDATE(!active->SetLayout({{"width", "1e200"}}));
    CHECK_UPDATE(!root.NeedsLayout({320, 240}));
    CHECK_UPDATE(active->SetWidth(48.25f) && active->SetWidth(64));
    const int before = leaf->calls_;
    root.Layout({320, 240});
    CHECK_UPDATE(leaf->calls_ == before && active->GetBounds().height() == 32);
    CHECK_UPDATE(active->SetWidth(64) && !root.NeedsLayout({320, 240}));
    root.Layout({320, 240}, YGDirectionRTL);
    CHECK_UPDATE(leaf->calls_ > before);
    CHECK_UPDATE(fixed->RemoveChild(*leaf));
    CHECK_UPDATE(fixed->AddChild(leaf));
    root.Layout({320, 240});
    CHECK_UPDATE(!leaf->GetBounds().isEmpty() || leaf->GetBounds().left() == 32);
}

void TestIdempotentUpdates() {
    {
        auto data = std::make_shared<DataModel>();
        auto action = std::make_shared<Command>("Export", [] {});
        CHECK_UPDATE(data->ResetRange(1'000'000) && data->Selection().SelectAll());
        int signals = 0;
        auto subscription = data->Observe([&](const auto&) { ++signals; });
        const auto start = allocations;
        for (int i = 0; i < 1000; ++i) {
            CHECK_UPDATE(data->ResetRange(1'000'000) && data->Selection().SelectAll());
            action->SetEnabled(true);
            action->SetTitle("Export");
            action->SetChecked(false);
        }
        CHECK_UPDATE(allocations == start && signals == 0);
    }

    std::string error;
    const auto repeat = [&](Element& view, std::initializer_list<Element::LayoutAttribute> attributes) {
        const auto apply = [&] {
            for (const auto& [name, value] : attributes) {
                const bool ok = view.TrySetAttribute(name, value, error);
                if (!ok) std::fprintf(stderr, "%s\n", error.c_str());
                CHECK_UPDATE(ok && error.empty());
            }
        };
        apply();
        view.Layout({320, 180});
        const auto revision = view.GetPaintRevision();
        const auto before = allocations;
        for (int i = 0; i < 1000; ++i) apply();
        CHECK_UPDATE(allocations == before);
        CHECK_UPDATE(revision == view.GetPaintRevision() && !view.NeedsLayout({320, 180}));
    };
#if !defined(XOS_UI_DISABLE_VIEW_TOOL_BAR) && !defined(XOS_UI_DISABLE_VIEW_MENU_BAR)
    {
        Bindings bindings;
        auto action = std::make_shared<Command>("Open", [] {});
        CHECK_UPDATE(bindings.AddCommand("open", action, Shortcut{'o'}, "open") &&
                     bindings.AddMenu("file", "File", "open"));
        ToolBar tools;
        MenuBar menu;
        CHECK_UPDATE(tools.SetCommands(bindings, "open") && menu.SetMenus(bindings, "file"));
        repeat(tools, {{"show-labels", "false"}, {"raised", "true"}, {"item-height", "30"},
                       {"gap", "4"}, {"button-color", "#eeeefe"}});
        repeat(menu, {{"text-color", "#333333"}, {"gap", "3"}, {"item-height", "26"}});
        const auto before = allocations;
        for (int i=0; i<1000; ++i) {
            CHECK_UPDATE(tools.SetCommands(bindings, "open") && menu.SetMenus(bindings, "file"));
            action->SetTitle("Open");
            action->SetChecked(false);
            action->SetEnabled(true);
        }
        CHECK_UPDATE(allocations == before);
    }
#endif
#if !defined(XOS_UI_DISABLE_VIEW_GRID_VIEW)
    GridView tiles;
    repeat(tiles, {{"columns","4"}, {"item-width","94"}, {"item-height","55"}, {"item-gap","6"},
                   {"item-background","#111111"}, {"item-border-color","#cccccc"},
                   {"item-radius","9"}, {"accent-color","#3377ff"}});
#endif
#if !defined(XOS_UI_DISABLE_VIEW_TABLE_VIEW)
    TableView table;
    repeat(table, {{"columns","Name|Kind|Time"}, {"column-widths","152|96|120"},
                   {"frozen-columns","1"}, {"row-height","32"}, {"sortable","true"}, {"editable","true"}});
#endif
#if !defined(XOS_UI_DISABLE_VIEW_TREE_TABLE_VIEW)
    TreeTableView outline;
    repeat(outline, {{"columns","Name|Kind|Size"}, {"column-editable","true|false|false"},
                     {"indent","18"}, {"show-icons","true"}, {"frozen-columns","1"}});
#endif
    Element view;
    repeat(view, {{"id", "main"}, {"width", "100%"}, {"height", "24"}, {"visible", "true"},
                  {"background", "#2299ff"}, {"opacity", "0.7"}, {"padding", "8"}, {"gap", "2"},
                  {"box-shadow", "0 3 8 0 #22112233, inset 1 1 2 0 #223344"}});
    const auto revision = view.GetPaintRevision();
    CHECK_UPDATE(!view.TrySetAttribute("opacity", "invalid-private-value", error));
    CHECK_UPDATE(error.find("#main") != std::string::npos && error.find("[0, 1]") != std::string::npos &&
                 error.find("private") == std::string::npos && view.GetOpacity() == .7f);
    CHECK_UPDATE(view.GetPaintRevision() == revision && !view.NeedsLayout({320, 180}));
    const std::string payload = "编译与输入状态需要保持一致 🧑‍💻 àä — long string";
    repeat(view, {{"tooltip", payload}});
#if !defined(XOS_UI_DISABLE_VIEW_SEGMENTED_CONTROL)
    SegmentedControl segments;
    repeat(segments, {{"items", "Overview|Activity|Files"}, {"selected-index", "1"},
                      {"selected-color", "#245FE0"}, {"text-color", "#667080"}});
#endif
#if !defined(XOS_UI_DISABLE_VIEW_BREADCRUMB)
    Breadcrumb path;
    repeat(path, {{"items", "Home|Work|2026|Desktop|Export"}, {"max-visible", "4"},
                  {"current-color", "#20242D"}});
#endif
#if !defined(XOS_UI_DISABLE_VIEW_TOAST)
    Toast toast;
    repeat(toast, {{"title", payload}, {"message", payload}, {"kind", "backup"}, {"meta", "68%"},
                   {"progress", "0.68"}, {"duration-ms", "0"}, {"surface-color", "#202020"}});
#endif
    auto mutableText = payload;
    const auto before = allocations;
    for (int i = 0; i < 10000; ++i) {
        CHECK_UPDATE(view.EmitEvent("change", payload) && view.EmitEvent("change", mutableText));
        CHECK_UPDATE(view.EmitEvent("change", std::string_view(payload)));
        CHECK_UPDATE(view.EmitEvent("change", "long string that does not fit in the short string buffer"));
    }
    CHECK_UPDATE(allocations == before);
    CHECK_UPDATE(view.AddEventListener("change", EventPhase::TARGET, [&](ViewEvent& event) {
        mutableText.clear();
        CHECK_UPDATE(std::get<std::string>(event.GetValue()) == payload);
    }));
    CHECK_UPDATE(view.EmitEvent("change", mutableText) && mutableText.empty());
#if !defined(XOS_UI_DISABLE_VIEW_TEXT_FIELD)
    struct Probe : TextField { using TextField::QueryTextInputState; } field;
    CHECK_UPDATE(field.SetText(payload));
    field.SetSelection(1, 4);
    repeat(field, {{"text", payload}, {"placeholder", payload}, {"input-type", "text"},
                   {"multiline", "false"}, {"max-length", "150"}, {"font-size", "17"},
                   {"text-color", "#223355"}, {"outline-color", "#221144"}, {"outline-width", "1"},
                   {"text-vertical-align", "center"}, {"scrollbar-track-color", "#ccbbaa"}});
    const auto state = field.QueryTextInputState(TextInputQuery::SUMMARY);
    CHECK_UPDATE(state.anchor_ == 1 && state.caret_ == 4 && field.GetText() == payload);
    CHECK_UPDATE(!field.TrySetAttribute("input-type", "integer", error) && field.GetText() == payload);
#endif
#if !defined(XOS_UI_DISABLE_VIEW_CHECK_BOX)
    CheckBox box;
    repeat(box, {{"checked", "true"}, {"text", payload}, {"text-align", "center"},
                 {"indicator-color", "#002244"}, {"disabled-text-color", "#113355"},
                 {"button-color", "#222222"}, {"pressed-color", "#333333"},
                 {"icon-position", "trailing"}, {"icon-gap", "4"}, {"icon-size", "20"},
                 {"focus-ring-color", "#111111"}, {"focus-ring-width", "1"}});
#endif
#if !defined(XOS_UI_DISABLE_VIEW_GRID_VIEW)
    {
        GridView grid;
        std::size_t created = 0, bound = 0;
        CHECK_UPDATE(grid.SetItemSize(90, 48) && grid.SetItems(1'000'000,
            [&] { ++created; return std::make_shared<Element>(); },
            [&](Element&, std::size_t index) { CHECK_UPDATE(index < 1'000'000); ++bound; }));
        const auto jump = [&](std::size_t i) {
            const auto prior = bound;
            grid.ScrollToIndex(3 * (2 + i * 7919 % 330000));
            grid.Layout({320, 180});
            CHECK_UPDATE(grid.GetRealizedCount() <= 18 && bound - prior <= 18);
        };
        for (std::size_t i = 0; i < 8; ++i) jump(i);
        const auto warm = allocations;
        for (std::size_t i = 8; i < 264; ++i) jump(i);
        CHECK_UPDATE(created <= 18 && warm == allocations);
    }
#endif
#if !defined(XOS_UI_DISABLE_VIEW_LIST_VIEW)
    ListView list;
    std::size_t created = 0, bound = 0;
    CHECK_UPDATE(list.SetItems(1000000, [&] { ++created; return std::make_shared<Element>(); },
        [&](Element&, std::size_t index) { CHECK_UPDATE(index < 1000000); ++bound; }));
    repeat(list, {{"row-height", "20"}, {"scrollbar", "true"}, {"scrollbar-gutter", "stable"},
                  {"scrollbar-thumb-color", "#223344"}});
    for (std::size_t i = 0; i < 250; ++i) {
        const auto prior = bound;
        list.ScrollTo((i * 7919 % 1000000) * 20.0);
        list.Layout({320, 180});
        CHECK_UPDATE(list.GetRealizedCount() <= 13 && bound - prior <= 13);
    }
    CHECK_UPDATE(created <= 13 && bound > 2000);
    const auto warm = allocations;
    for (std::size_t i = 1; i <= 256; ++i) {
        list.ScrollTo((i * 7919 % 999900 + 2) * 20.0);
        list.Layout({320, 180});
    }
    CHECK_UPDATE(allocations == warm && created <= 13);
    std::printf("PASS million-row viewport: %zu views created, %zu row bindings\n", created, bound);
#endif
    std::puts("PASS repeated property updates and unobserved UTF-8 events: zero new and redundant invalidations");
}

void TestEvents() {
    auto parent = std::make_shared<ElementGroup>();
    auto target = std::make_shared<Element>();
    CHECK_UPDATE(parent->AddChild(target));
    std::string order;
    auto ignored = parent->Subscribe("change", [&](ViewEvent&) { order += 'x'; });
    CHECK_UPDATE(!target->HasEventSubscriber("change"));
    auto capture = parent->Subscribe("change", [&](ViewEvent&) { order += 'c'; }, EventPhase::CAPTURE);
    auto bubble = parent->Subscribe("change", [&](ViewEvent& e) {
        order += 'b';
        e.PreventDefault();
    }, EventPhase::BUBBLE);
    CHECK_UPDATE(target->HasEventSubscriber("change"));
    Element::Subscription first, second, next;
    first = target->Subscribe("change", [&](ViewEvent&) {
        order += 'a';
        first.Reset();
        second.Reset();
        next = target->Subscribe("change", [&](ViewEvent&) { order += 'n'; });
    });
    second = target->Subscribe("change", [&](ViewEvent&) { order += 'z'; });
    CHECK_UPDATE(!target->EmitEvent("change") && order == "cab");
    CHECK_UPDATE(!target->EmitEvent("change") && order == "cabcnb");
    capture.Reset();
    bubble.Reset();
    { auto moved = std::move(next); CHECK_UPDATE(moved && !next); }
    CHECK_UPDATE(!target->HasEventSubscriber("change"));
    auto name = std::string(100, 'd');
    int nested = 0;
    auto nestedToken = target->Subscribe(name, [&](ViewEvent& e) {
        if (++nested == 1) {
            CHECK_UPDATE(target->EmitEvent(name));
            name.clear();
            CHECK_UPDATE(e.GetType().size() == 100);
        }
    });
    CHECK_UPDATE(target->EmitEvent(name) && nested == 2);
    std::weak_ptr<Element> life = target;
    auto destroy = target->Subscribe("click", [&](ViewEvent&) {
        CHECK_UPDATE(parent->RemoveChild(*target));
        target.reset();
        CHECK_UPDATE(!life.expired());
    });
    CHECK_UPDATE(target->EmitEvent("click") && life.expired() && !destroy);
}

void TestTitleBars() {
    for (auto backend : {BackendKind::APPKIT, BackendKind::WINDOWS, BackendKind::X11,
                         BackendKind::WAYLAND}) {
        WindowOptions options;
        CHECK_UPDATE(options.ResolveTitleBar(backend) && !options.borderless_);
        options.custom_title_bar_ = true;
        CHECK_UPDATE(options.ResolveTitleBar(backend));
        CHECK_UPDATE(options.borderless_ == (backend != BackendKind::APPKIT));
        CHECK_UPDATE(options.extend_content_into_titlebar_ == (backend == BackendKind::APPKIT));
        options.layered_ = true;
        CHECK_UPDATE(options.ResolveTitleBar(backend) == (backend == BackendKind::WINDOWS));
    }
}

void TestAnimationUpdates() {
    auto view = std::make_shared<Element>();
    double value = -1;
    int done = 0;
    auto handle = view->Animate().Paused().Ease("linear").Value(12, 92, [&](double x) {
        value = x;
    }).OnComplete([&] { ++done; }).Play(200ms);
    CHECK_UPDATE(handle && handle.IsPaused() && value == -1);
    CHECK_UPDATE(handle.Seek(50ms) && value == 32);
    const auto before = allocations;
    for (int i = 0; i < 1000; ++i) {
        CHECK_UPDATE(handle.SeekProgress(i / 1000.));
    }
    CHECK_UPDATE(allocations == before && done == 0);
    CHECK_UPDATE(handle.Resume() && handle.Complete() && value == 92 && done == 1);
    CHECK_UPDATE(!view->Animate().Value(NAN, 1, [](double) {}).Play());
    CHECK_UPDATE(!view->Animate().Value(0, 1, {}).Play());
    CHECK_UPDATE(!view->Animate().Opacity(2).OnUpdate([](double) {}).Play());

    auto group = view->Animate().X(100).Opacity(0).Ease("out").Paused()
        .OnUpdate([&](Element& owner, double t) {
            CHECK_UPDATE(&owner == view.get());
            CHECK_UPDATE(std::abs(owner.GetTransform().getTranslateX() - t * 100) < .001);
            CHECK_UPDATE(std::abs(owner.GetOpacity() - (1 - t)) < .001);
            value = t;
        }).Play(300);
    CHECK_UPDATE(group.SeekProgress(.5) && value > .5 && value < 1);
    const double sample = value;
    auto replaced = view->MoveTo(0, 0);
    CHECK_UPDATE(replaced && !group && replaced.Complete() && value == sample);
    auto reverse = view->Animate().Reverse().Alternate().Loop(2).Ease("linear")
        .OnUpdate([&](double t) { value = t; }).Play(100);
    CHECK_UPDATE(reverse.Seek(25ms) && value == .75 && reverse.Seek(125ms) && value == .25);
    CHECK_UPDATE(reverse.Complete() && value == 1);
    AnimationHandle self;
    self = view->Animate().OnUpdate([&](double) { self.Stop(); }).OnComplete([&] { ++done; }).Play();
    CHECK_UPDATE(self.SeekProgress(.5) && !self && done == 1);
}

void TestSimpleAnimation() {
    auto node = std::make_shared<Element>();
    CHECK_UPDATE(node->SetSize({24, 20}) && node->SetTransform(SkMatrix::Translate(8, 12)));
    node->Layout({200, 120});
    int finished = 0;
    const auto start = allocations;
    auto plan = node->Animate().X(88).Scale(1.5f).Opacity(.4f).Duration(200).Ease("linear");
    CHECK_UPDATE(start == allocations && node->GetOpacity() == 1);
    auto motion = plan.OnComplete([&] { ++finished; }).Play();
    CHECK_UPDATE(motion && motion.GetDuration() == 200ms && motion.SeekProgress(.5));
    auto sample = node->GetTransform();
    CHECK_UPDATE(sample.getTranslateX() == 48 && sample.getTranslateY() == 12 &&
                 sample.getScaleX() == 1.25f && std::abs(node->GetOpacity() - .7f) < 1e-5f);
    CHECK_UPDATE(!node->NeedsLayout({200, 120}));
    CHECK_UPDATE(!node->Animate().Opacity(1.1f).Play() && !node->Animate().X(NAN).Play());
    CHECK_UPDATE(!node->Animate().X(80).Ease("invalid").Play() && !node->Animate().Y(1).Play(-1));
    CHECK_UPDATE(!node->Animate("x(80) unknown(4)") && !node->Animate("x(80) delay(-1)"));
    CHECK_UPDATE(motion && node->GetTransform() == sample);
    auto replacement = node->Animate().X(12).Spring().Play(240ms);
    CHECK_UPDATE(replacement && !motion && replacement.Seek(0ms) && node->GetTransform() == sample);
    CHECK_UPDATE(replacement.Complete() && finished == 0);
    CHECK_UPDATE(node->GetTransform().getTranslateX() == 12 &&
                 node->GetTransform().getTranslateY() == 12 && node->GetTransform().getScaleX() == 1.25f);
    CHECK_UPDATE(plan.Play().Complete() && finished == 1);
    CHECK_UPDATE(node->FadeOut().Complete() && node->GetOpacity() == 0);
    CHECK_UPDATE(node->FadeIn(160).Complete() && node->GetOpacity() == 1);
    auto entering = node->FadeIn();
    CHECK_UPDATE(entering && node->GetOpacity() == 0 && entering.Complete());
    CHECK_UPDATE(node->MoveTo(12, 18).Complete() && node->ScaleTo(1).Complete());
    auto spin = node->Animate().Rotate(360).Ease("linear").Play(400);
    CHECK_UPDATE(spin.Seek(100ms) && std::abs(node->GetTransform().getSkewY() - 1) < 1e-5f);
    CHECK_UPDATE(spin.Complete() && node->GetTransform().getTranslateY() == 18);
    auto both = node->Animate("width(80) height(60) duration(100ms) loop(2) alternate() ease(linear)");
    CHECK_UPDATE(both && both.GetDuration() == 200ms && both.Seek(50ms));
    node->Layout({200, 120});
    CHECK_UPDATE(node->GetBounds().width() == 52 && node->GetBounds().height() == 40);
    CHECK_UPDATE(both.Complete());
    auto orphan = node->Animate().Move(9, 8);
    node.reset();
    CHECK_UPDATE(!orphan.Play());
    std::string error;
    auto code = BuildLayout(Builder::Column().Opacity(.2f).Animate("x(60) opacity(1) duration(100) ease(linear)"), {}, error);
    auto xml = BuildLayoutXml("<Column animate='x(60) opacity(1) duration(100) ease(linear)' opacity='0.2'/>", {}, error);
    for (auto& view : {code, xml}) {
        CHECK_UPDATE(view && view->GetOpacity() == .2f && view->FinishAnimation(1));
        CHECK_UPDATE(view->GetTransform().getTranslateX() == 60 && view->GetOpacity() == 1);
    }
    CHECK_UPDATE(!BuildLayoutXml("<Column animate='duration(100) scale(-1)'/>", {}, error) &&
                 error.find("animate") != std::string::npos);
    std::puts("PASS simple animation, interruption, grouped endpoints, full turn and XML parity");
}

void TestAnimationLifecycle() {
    using S = AnimationState;
    std::vector<S> states;
    int completed = 0;
    auto root = std::make_shared<ElementGroup>();
    auto a = std::make_shared<Element>();
    auto b = std::make_shared<Element>();
    CHECK_UPDATE(root->AddChild(a) && root->AddChild(b));
    const auto observe = [&](S state) { states.push_back(state); };
    auto h = a->Animate().X(90).OnComplete([&] { ++completed; }).OnState(observe).Play(300);
    CHECK_UPDATE(h && h.Pause() && h.Resume() && h.Stop() && !h.Stop() && !h.Complete());
    CHECK_UPDATE(states == std::vector<S>({S::RUNNING, S::PAUSED, S::RUNNING, S::CANCELLED}));
    CHECK_UPDATE(completed == 0);
    states.clear();
    h = a->Animate().Y(44).OnComplete([&] { ++completed; }).OnState(observe).Play();
    CHECK_UPDATE(h.Complete() && completed == 1 && !h.Stop());
    CHECK_UPDATE(states == std::vector<S>({S::RUNNING, S::COMPLETED}));
    states.clear();
    h = a->MoveTo(20, 30);
    CHECK_UPDATE(h.OnState(observe));
    auto next = a->MoveTo(80, 70);
    CHECK_UPDATE(!h && next && states == std::vector<S>({S::RUNNING, S::CANCELLED}));
    CHECK_UPDATE(next.Pause());
    std::weak_ptr<int> lifetime;
    {
        auto token = std::make_shared<int>(0);
        lifetime = token;
        b->SetAnimationLoop([token](double) {});
    }
    bool cancelled = false;
    auto delayed = b->Animate().Opacity(.3f).Delay(3000).Loop().OnState([&](S state) {
        if (state == S::CANCELLED) {
            cancelled = true;
            CHECK_UPDATE(!b->MoveTo(1, 2));
        }
    }).Play();
    CHECK_UPDATE(delayed && !lifetime.expired());
    root->SetVisible(false);
    CHECK_UPDATE(!next && !delayed && lifetime.expired() && cancelled && !a->FadeOut());
    root->SetVisible(true);
    CHECK_UPDATE(!next.Resume() && !delayed.Restart());
    h = a->MoveTo(60, 80);
    CHECK_UPDATE(h && root->RemoveChild(*a) && !h && root->AddChild(a) && !h);

    const AnimationOptions timing{.duration_ = 100ms, .easing_ = Easing{}};
    auto group = CreateTimeline(*root);
    group.Add(*a, {.opacity_ = 0}, timing, 0ms).Add(*b, {.opacity_ = 0}, timing, 0ms);
    auto clips = group.Prepare();
    CHECK_UPDATE(clips && clips.Seek(25ms));
    const auto pose = a->GetOpacity();
    a->SetVisible(false);
    a->SetVisible(true);
    CHECK_UPDATE(clips.Seek(75ms) && a->GetOpacity() == pose && b->GetOpacity() < pose);
    CHECK_UPDATE(root->RemoveChild(*b) && !clips);
    auto child = a->Animate().Y(10).Loop().Play();
    auto parent = root->Animate().X(10).OnState([&](S state) {
        if (state == S::CANCELLED) root->SetVisible(false);
    }).Play();
    CHECK_UPDATE(child && parent);
    root->StopAnimations();
    CHECK_UPDATE(!parent && !child && !root->IsVisible());

    std::string error;
    std::vector<std::string> events;
    auto xml = BuildLayoutXml(
        "<Column on-animation-state='watch' animate='opacity(0.5)'/>",
        {.on_event_ = [&](std::string_view name, ViewEvent& event) {
            CHECK_UPDATE(name == "watch" && event.GetType() == "animation-state");
            events.push_back(std::get<std::string>(event.GetValue()));
        }}, error);
    CHECK_UPDATE(xml);
    xml->StopAnimations();
    CHECK_UPDATE(events == std::vector<std::string>({"running", "cancelled"}));
    std::puts("PASS animation states, cancellation, hidden ancestors and timeline retirement");
}

using Kind = BackgroundFill::Kind;
void TestAnimation() {
    auto root = std::make_shared<ElementGroup>();
    auto panel = std::make_shared<Element>();
    CHECK_UPDATE(root->AddChild(panel) && panel->SetSize({0, 16}));
    const AnimationOptions timing{.duration_ = 100ms, .easing_ = Easing{}, .autoplay_ = false};
    auto width = Animate(*panel, {.width_ = 100.5f}, timing);
    auto height = Animate(*panel, {.height_ = 32}, timing);
    CHECK_UPDATE(width.Seek(50ms) && height.SeekProgress(0.5));
    root->Layout({300, 100});
    CHECK_UPDATE(panel->GetBounds().width() == 50 && panel->GetBounds().height() == 24);
    auto back = Animate(*panel, {.width_ = 0}, timing);
    CHECK_UPDATE(!width && height && back && back.SeekProgress(0.25));
    root->Layout({300, 100});
    CHECK_UPDATE(panel->GetBounds().width() == 38);
    CHECK_UPDATE(back.Resume() && back.Reset() && back.IsPaused());
    CHECK_UPDATE(!Animate(*panel, {.width_ = -1}) && !Animate(*panel, {.from_height_ = NAN}));
    CHECK_UPDATE(!Animate(*panel, {.keyframes_ = {{.offset_ = 0.3, .width_ = NAN}}}));
    CHECK_UPDATE(back.Complete() && height.Complete());
    auto timeline = CreateTimeline(*root);
    timeline.Add(*panel, {.width_ = 120, .height_ = 64,
                          .keyframes_ = {{.offset_ = 0.5, .width_ = 40}}}, timing)
            .Add(*panel, {.height_ = 0}, timing);
    auto handle = timeline.Prepare();
    CHECK_UPDATE(handle && handle.Seek(50ms));
    root->Layout({300, 100});
    CHECK_UPDATE(panel->GetBounds().width() == 40 && panel->GetBounds().height() == 48);
    CHECK_UPDATE(handle.Seek(150ms));
    root->Layout({300, 100});
    CHECK_UPDATE(panel->GetBounds().width() == 120 && panel->GetBounds().height() == 32);
    CHECK_UPDATE(handle.Reset());
    root->Layout({300, 100});
    CHECK_UPDATE(panel->GetBounds().width() == 0 && panel->GetBounds().height() == 32);
}

void TestTextAndImages() {
#if !defined(XOS_UI_DISABLE_VIEW_LABEL)
    ElementGroup root;
    auto text = std::make_shared<Label>("AAAA");
    CHECK_UPDATE(root.SetAttribute("align-items", "start"));
    CHECK_UPDATE(root.AddChild(text));
    root.Layout({300, 200});
    const auto before = text->GetBounds();
    CHECK_UPDATE(text->SetAttribute("letter-spacing", "2px"));
    CHECK_UPDATE(text->SetAttribute("line-height", "30"));
    root.Layout({300, 200});
    CHECK_UPDATE(text->GetBounds().width() > before.width());
    CHECK_UPDATE(std::abs(text->GetBounds().height() - 30) <= 1);
    CHECK_UPDATE(text->SetAttribute("line-height", "30px") && !root.NeedsLayout({300, 200}));
    CHECK_UPDATE(!text->SetAttribute("letter-spacing", "nan"));
    CHECK_UPDATE(!text->SetAttribute("line-height", "-20%"));
    CHECK_UPDATE(text->SetAttribute("line-height", "150%"));
    CHECK_UPDATE(text->SetAttribute("letter-spacing", "normal"));
    root.Layout({300, 200});
    CHECK_UPDATE(std::abs(text->GetBounds().height() - 19.5f) <= 1);
    CHECK_UPDATE(text->SetSize({100, 32}));
    root.Layout({300, 200});
    text->SetText("Fixed dimensions");
    CHECK_UPDATE(!root.NeedsLayout({300, 200}));
    CHECK_UPDATE(text->SetAttribute("width", "auto") && root.NeedsLayout({300, 200}));
#endif
#if !defined(XOS_UI_DISABLE_VIEW_IMAGE)
    auto source = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(2, 1));
    auto dest = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(10, 10));
    auto& canvas = *source->getCanvas();
    canvas.clear(SK_ColorRED);
    canvas.clipRect(SkRect::MakeXYWH(1, 0, 1, 1));
    canvas.clear(SK_ColorBLUE);
    ImageView image;
    image.SetImage(source->makeImageSnapshot());
    CHECK_UPDATE(image.SetSize({10, 10}));
    image.Layout({10, 10});
    SkPixmap pixel;
    CHECK_UPDATE(image.SetAttribute("object-fit", "tile"));
    image.Paint(*dest->getCanvas());
    CHECK_UPDATE(dest->peekPixels(&pixel));
    CHECK_UPDATE(pixel.getColor(8, 9) == SK_ColorRED && pixel.getColor(9, 9) == SK_ColorBLUE);
    CHECK_UPDATE(image.SetAttribute("object-fit", "cover"));
    CHECK_UPDATE(image.SetAttribute("object-position", "100% 1"));
    CHECK_UPDATE(!image.SetAttribute("object-position", "101% .5"));
    CHECK_UPDATE(!image.SetAttribute("object-position", "0 0 1"));
    CHECK_UPDATE(!image.SetObjectPosition({-1, 0}));
    image.Paint(*dest->getCanvas());
    CHECK_UPDATE(pixel.getColor(9, 9) == SK_ColorBLUE);
    CHECK_UPDATE(image.SetAttribute("image-tint", "#00ff00"));
    CHECK_UPDATE(!image.SetAttribute("image-tint", "#bogus"));
    CHECK_UPDATE(image.SetAttribute("object-fit", "fill"));
    image.Paint(*dest->getCanvas());
    CHECK_UPDATE(pixel.getColor(0, 0) == SK_ColorGREEN);
    CHECK_UPDATE(image.SetAttribute("image-tint", "none"));
    image.Paint(*dest->getCanvas());
    CHECK_UPDATE(pixel.getColor(0, 0) == SK_ColorRED);
#endif
}

void TestCompositing() {
    auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(80, 80));
    auto& canvas = *surface->getCanvas();
    SkPixmap pixel;
    auto root = std::make_shared<ElementGroup>();
    auto child = std::make_shared<Element>();
    root->SetBackground(SK_ColorGREEN);
    child->SetBackground(SK_ColorRED);
    CHECK_UPDATE(root->AddChild(child) && child->SetSize({40, 80}));
    root->Layout({80, 80});
    auto render = [&] {
        canvas.clear(SK_ColorTRANSPARENT);
        root->Paint(canvas);
        CHECK_UPDATE(surface->peekPixels(&pixel));
    };
    // Verify that public inline access and the linked Skia agree on the path ABI.
    const auto path = SkPath::Circle(4, 4, 3).makeFillType(SkPathFillType::kEvenOdd);
    if (path.getFillType() != SkPathFillType::kEvenOdd) {
        std::fprintf(stderr, "SkPath ABI mismatch. Check --ui_skia_path=pathdata or legacy.\n");
        std::abort();
    }
    constexpr auto swapRB = "0 0 1 0 0  0 1 0 0 0  1 0 0 0 0  0 0 0 1 0";
    CHECK_UPDATE(root->SetAttribute("layer-color-matrix", swapRB));
    CHECK_UPDATE(root->SetAttribute("clip-path", "evenodd M0 0H80V80H0Z M10 10H30V30H10Z"));
    const auto revision = root->GetPaintRevision();
    const auto start = allocations;
    for (int i = 0; i < 1000; ++i) CHECK_UPDATE(root->SetAttribute("layer-color-matrix", swapRB));
    CHECK_UPDATE(allocations == start && revision == root->GetPaintRevision());
    CHECK_UPDATE(!root->SetAttribute("layer-color-matrix", "nan 1 0"));
    render();
    CHECK_UPDATE(pixel.getColor(20, 20) == SK_ColorTRANSPARENT);
    CHECK_UPDATE(pixel.getColor(20, 60) == SK_ColorBLUE && pixel.getColor(60, 60) == SK_ColorGREEN);
    CHECK_UPDATE(root->SetAttribute("layer-color-matrix", "none"));
    CHECK_UPDATE(root->SetClipPath(SkPath::Circle(40, 40, 35)));
    root->SetAlphaMask(SkShaders::Color(0x80ffffff));
    render();
    CHECK_UPDATE(pixel.getColor(0, 0) == SK_ColorTRANSPARENT);
    CHECK_UPDATE(SkColorGetA(pixel.getColor(20, 40)) == 128);
    CHECK_UPDATE(SkColorGetA(pixel.getColor(60, 40)) == 128);
    root->SetAlphaMask(nullptr);
    root->ClearClipPath();
    CHECK_UPDATE(root->SetAttribute("layer-blur", "4") && !root->SetLayerBlur(NAN));
    CHECK_UPDATE(root->GetLayerBlur() == 4);
    render();
    CHECK_UPDATE(SkColorGetR(pixel.getColor(39, 40)) > 50 &&
                 SkColorGetG(pixel.getColor(39, 40)) > 50);
    CHECK_UPDATE(root->SetAttribute("layer-blur", "none"));
    CHECK_UPDATE(child->SetLayerBlendMode(SkBlendMode::kMultiply));
    render();
    CHECK_UPDATE(pixel.getColor(20, 40) == SK_ColorBLACK);
    CHECK_UPDATE(pixel.getColor(60, 40) == SK_ColorGREEN);
    CHECK_UPDATE(child->SetLayerBlendMode(SkBlendMode::kSrcOver));
    OutlineStroke edge{.width_ = 4, .paint_ = {.color_ = SK_ColorBLUE},
                       .align_ = OutlineStroke::Align::OUTSIDE};
    CHECK_UPDATE(child->SetOutlineStrokes({edge}));
    render();
    CHECK_UPDATE(pixel.getColor(39, 40) == SK_ColorRED);
    CHECK_UPDATE(pixel.getColor(42, 40) == SK_ColorBLUE);
    CHECK_UPDATE(pixel.getColor(45, 40) == SK_ColorGREEN);
    edge.align_ = OutlineStroke::Align::CENTER;
    edge.dashes_ = {4, 4};
    CHECK_UPDATE(child->SetOutlineStrokes({edge}));
    render();
    CHECK_UPDATE(pixel.getColor(39, 40) != pixel.getColor(39, 44));
    edge.dashes_ = {4, -2};
    CHECK_UPDATE(!child->SetOutlineStrokes({edge}));
    CHECK_UPDATE(child->SetOutlineStrokes({}));

    // A transparent intermediate group must not hide the destination from
    // its children when its tile cache is enabled or reused across mutations.
    root->SetBackground(SK_ColorTRANSPARENT);
    root->SetTileCaching(true);
    const auto overGreen = [&] {
        // The first update can be drawn directly before the cache settles.
        for (int i = 0; i < 3; ++i) {
            canvas.clear(SK_ColorGREEN);
            root->Paint(canvas);
        }
        return pixel.getColor(20, 40);
    };
    CHECK_UPDATE(overGreen() == SK_ColorRED);
    CHECK_UPDATE(child->SetLayerBlendMode(SkBlendMode::kMultiply));
    CHECK_UPDATE(overGreen() == SK_ColorBLACK);
    CHECK_UPDATE(child->SetLayerBlendMode(SkBlendMode::kSrcOver));
    CHECK_UPDATE(overGreen() == SK_ColorRED);
    edge.dashes_.clear();
    edge.align_ = OutlineStroke::Align::OUTSIDE;
    edge.paint_.blend_ = SkBlendMode::kMultiply;
    CHECK_UPDATE(child->SetOutlineStrokes({edge}));
    CHECK_UPDATE(overGreen() == SK_ColorRED && pixel.getColor(42, 40) == SK_ColorBLACK);
}

void TestFills() {
    auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(101, 101));
    auto& canvas = *surface->getCanvas();
    SkPixmap pixel;
    Element view;
    view.Layout({101, 101});
    BackgroundFill ramp{.kind_ = Kind::LINEAR, .stops_ = {
        {0, SK_ColorRED}, {0.5f, SK_ColorGREEN}, {1, SK_ColorBLUE}}};
    auto draw = [&] {
        canvas.clear(SK_ColorTRANSPARENT);
        view.Paint(canvas);
        CHECK_UPDATE(surface->peekPixels(&pixel));
    };
    CHECK_UPDATE(view.SetBackgroundFills({{.kind_ = Kind::LINEAR, .to_ = {0, 0},
                                           .stops_ = {{1, SK_ColorBLUE}}}}));
    draw();
    CHECK_UPDATE(pixel.getColor(50, 50) == SK_ColorBLUE);
    CHECK_UPDATE(view.SetBackgroundFills({ramp}));
    draw();
    CHECK_UPDATE(SkColorGetR(pixel.getColor(0, 50)) > 245);
    CHECK_UPDATE(SkColorGetG(pixel.getColor(50, 50)) > 245);
    CHECK_UPDATE(SkColorGetB(pixel.getColor(100, 50)) > 245);
    ramp.from_ = {0.5f, 0.5f};
    ramp.to_ = {1, 0.5f};
    ramp.axis_ = SkPoint::Make(0.5f, 1);
    for (auto kind : {Kind::RADIAL, Kind::ANGULAR, Kind::DIAMOND}) {
        ramp.kind_ = kind;
        CHECK_UPDATE(view.SetBackgroundFills({ramp}));
        draw();
        CHECK_UPDATE(pixel.getColor(90, 50) != pixel.getColor(70, 80));
        if (kind != Kind::ANGULAR) {
            CHECK_UPDATE(SkColorGetR(pixel.getColor(50, 50)) >= 250);
            CHECK_UPDATE(SkColorGetB(pixel.getColor(100, 50)) >= 245);
        }
    }
    CHECK_UPDATE(view.SetBackgroundFills({{.color_ = SK_ColorRED},
        {.color_ = SK_ColorBLUE, .opacity_ = 0.5f}}));
    ramp.stops_[1].position_ = NAN;
    CHECK_UPDATE(!view.SetBackgroundFills({ramp}));
    draw();
    CHECK_UPDATE(std::abs(static_cast<int>(SkColorGetB(pixel.getColor(50, 50))) - 128) <= 1);
    CHECK_UPDATE(std::abs(static_cast<int>(SkColorGetR(pixel.getColor(50, 50))) - 128) <= 1);
    CHECK_UPDATE(view.SetBackgroundGradient(0, SK_ColorGREEN, SK_ColorGREEN));
    draw();
    CHECK_UPDATE(pixel.getColor(50, 50) == SK_ColorGREEN);
    CHECK_UPDATE(view.SetBackgroundFills({}));
    draw();
    CHECK_UPDATE(pixel.getColor(50, 50) == SK_ColorTRANSPARENT);
}

// Cross-check the normalized basis and stop interpolation independently of Skia.
// Compare premultiplied channels, since RGB is undefined for a transparent pixel.
int ReferenceError(const BackgroundFill& fill, const SkPixmap& pixels, int x, int y) {
    const double a = fill.to_.x() - fill.from_.x();
    const double b = fill.axis_->x() - fill.from_.x();
    const double c = fill.to_.y() - fill.from_.y();
    const double d = fill.axis_->y() - fill.from_.y();
    const double u = (x + .5) / pixels.width() - fill.from_.x();
    const double v = (y + .5) / pixels.height() - fill.from_.y();
    const double det = a * d - b * c;
    const double s = (d * u - b * v) / det;
    const double t = (a * v - c * u) / det;
    double offset = s;
    if (fill.kind_ == Kind::RADIAL) offset = std::hypot(s, t);
    if (fill.kind_ == Kind::DIAMOND) offset = std::abs(s) + std::abs(t);
    if (fill.kind_ == Kind::ANGULAR) {
        offset = std::atan2(t, s) / (2 * std::numbers::pi);
        if (offset < 0) offset += 1;
    }
    auto next = std::ranges::upper_bound(fill.stops_, offset, {}, &GradientStop::position_);
    auto left = next == fill.stops_.begin() ? next : next - 1;
    if (next == fill.stops_.end()) next = left;
    const double ratio = next == left ? 0 :
        (offset - left->position_) / (next->position_ - left->position_);
    const auto actual = pixels.getColor(x, y);
    const auto channel = [](SkColor color, int shift) { return static_cast<double>((color >> shift) & 255); };
    const auto expected = [&](int shift) {
        return std::lerp(channel(left->color_, shift), channel(next->color_, shift), ratio);
    };
    const double alpha = expected(24) * fill.opacity_;
    const double actualAlpha = SkColorGetA(actual);
    double error = std::abs(alpha - actualAlpha);
    for (auto shift : {0, 8, 16}) {
        error = std::max(error, std::abs(expected(shift) * alpha -
                                         channel(actual, shift) * actualAlpha) / 255);
    }
    return static_cast<int>(std::round(error));
}

// Share one GPU readback across 128 samples. The atlas and readback buffers
// are local to the test, never attached to the application's render loop.
class GpuFillBatch {
public:
    explicit GpuFillBatch(SkCanvas& device)
        : surface_(device.makeSurface(info_.makeColorType(kRGBA_8888_SkColorType))),
          cpu_(info_.computeMinByteSize()),
          gpu_(info_.computeMinByteSize()) {
        CHECK_UPDATE(surface_ && device.recordingContext() &&
                     surface_->recordingContext() == device.recordingContext());
    }

    void Add(Element& view, const SkPixmap& pixels, int frame, const std::string& node) {
        auto& canvas = *surface_->getCanvas();
        if (!size_) canvas.clear(SK_ColorTRANSPARENT);
        const int x = (size_ % columns) * width;
        const int y = (size_ / columns) * height;
        {
            SkAutoCanvasRestore restore(&canvas, true);
            canvas.translate(x, y);
            view.Paint(canvas);
        }
        for (int row = 0; row < height; ++row) {
            std::memcpy(cpu_.data() + (row + y) * info_.minRowBytes() + 4 * x,
                        pixels.addr(0, row), width * 4);
        }
        keys_[size_] = {frame, node};
        if (++size_ == columns * rows) Flush();
    }

    void Finish() {
        Flush();
        std::printf("CPU/GPU gradients: %d paints, %lld pixels, %lld outside 3, "
                    "%d affected paints, peak %d, %d/%d probe differences above 3\n",
                    total_, 1LL * total_ * width * height, over_, affected_, peak_,
                    probes_, total_ * 3);
        std::fflush(stdout);
        CHECK_UPDATE(total_ && !over_);
    }

private:
    static constexpr int width = 64, height = 48, columns = 16, rows = 8;
    const SkImageInfo info_ = SkImageInfo::MakeN32Premul(width * columns, height * rows);
    sk_sp<SkSurface> surface_;
    std::vector<unsigned char> cpu_, gpu_;
    std::array<std::pair<int, std::string>, columns * rows> keys_;
    int size_ = 0, total_ = 0, peak_ = 0, affected_ = 0, probes_ = 0;
    long long over_ = 0;

    void Flush() {
        if (!size_) return;
        CHECK_UPDATE(surface_->readPixels(info_, gpu_.data(), info_.minRowBytes(), 0, 0));
        for (int cell = 0; cell < size_; ++cell) {
            const int left = (cell % columns) * width, top = (cell / columns) * height;
            int errors = 0, peak = 0;
            for (int y = 0; y < height; ++y) {
                auto offset = (y + top) * info_.minRowBytes() + left * 4;
                for (int x = 0; x < width; ++x, offset += 4) {
                    int diff = 0;
                    for (int c = 0; c < 4; ++c) {
                        diff = std::max(diff, std::abs(cpu_[offset + c] - gpu_[offset + c]));
                    }
                    peak = std::max(peak, diff);
                    if (diff <= 3) continue;
                    ++errors;
                    if ((x == 8 && y == 14) || (x == 32 && y == 24) || (x == 51 && y == 4)) {
                        ++probes_;
                    }
                }
            }
            if (errors) {
                ++affected_;
                std::printf("gpu-delta,%d,%s,%d,%d\n", keys_[cell].first,
                            keys_[cell].second.c_str(), errors, peak);
            }
            peak_ = std::max(peak_, peak);
            over_ += errors;
        }
        total_ += size_;
        size_ = 0;
    }
};

int ColorDelta(SkColor a, SkColor b) {
    int delta = 0;
    for (int shift : {0, 8, 16, 24}) {
        const int x = (a >> shift) & 255, y = (b >> shift) & 255;
        delta = std::max(delta, std::abs(x - y));
    }
    return delta;
}

// Render each reference position into one scissored pixel. Read a strip
// at a time so the GPU never needs to synchronize once per sample.
class ReferenceStrip {
public:
    explicit ReferenceStrip(SkCanvas& device)
        : surface_(device.makeSurface(info_.makeColorType(kRGBA_8888_SkColorType))) {
        CHECK_UPDATE(surface_ && device.recordingContext() == surface_->recordingContext());
    }

    void Add(Element& view, float x, float y, SkColor cpu, SkColor png, int frame) {
        auto& canvas = *surface_->getCanvas();
        if (!size_) canvas.clear(SK_ColorTRANSPARENT);
        {
            SkAutoCanvasRestore restore(&canvas, true);
            canvas.clipIRect(SkIRect::MakeXYWH(size_, 0, 1, 1));
            canvas.translate(size_ + .5f - 64 * x, .5f - 48 * y);
            view.Paint(canvas);
        }
        inputs_[size_] = {cpu, png, frame};
        if (++size_ == width) Flush();
    }

    void Finish() {
        Flush();
        std::printf("GPU reference pixels %d, outside PNG tolerance %d, "
                    "CPU/GPU peak %d, differing verdicts %d\n", total_, outside_, peak_, changed_);
        CHECK_UPDATE(total_ && peak_ <= 3 && !changed_);
    }

private:
    static constexpr int width = 256;
    const SkImageInfo info_ = SkImageInfo::MakeN32Premul(width, 1);
    sk_sp<SkSurface> surface_;
    struct Sample { SkColor cpu, png; int frame; };
    std::array<Sample, width> inputs_;
    int size_ = 0, total_ = 0, peak_ = 0, outside_ = 0, changed_ = 0;

    void Flush() {
        if (!size_) return;
        std::array<SkColor, width> data;
        SkPixmap pixels(info_, data.data(), info_.minRowBytes());
        CHECK_UPDATE(surface_->readPixels(pixels, 0, 0));
        for (int i = 0; i < size_; ++i) {
            const auto gpu = pixels.getColor(i, 0);
            const auto& [cpu, png, frame] = inputs_[i];
            peak_ = std::max(peak_, ColorDelta(gpu, cpu));
            const auto delta = ColorDelta(gpu, png);
            if (delta > 3) {
                ++outside_;
                std::printf("gpu-reference-delta,%d,%d,%d\n", frame, total_ + i, delta);
            }
            changed_ += (delta > 3) != (ColorDelta(cpu, png) > 3);
        }
        total_ += size_;
        size_ = 0;
    }
};

// Each input line is a standalone paint, without document text or image data.
void ReplayFills(const char* path, bool reference = false, SkCanvas* gpu = nullptr) {
    std::optional<GpuFillBatch> batch;
    std::optional<ReferenceStrip> strip;
    if (gpu && reference) strip.emplace(*gpu);
    if (gpu && !reference) batch.emplace(*gpu);
    std::ifstream input(path);
    CHECK_UPDATE(input.is_open());
    auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(64, 48));
    auto& canvas = *surface->getCanvas();
    Element view;
    view.Layout({64, 48});
    int frame, count, total = 0, failed = 0;
    int mismatches = 0, maxError = 0;
    int checked = 0, deviations = 0;
    std::string node, kind;
    while (input >> frame) {
        BackgroundFill fill;
        SkPoint axis;
        input >> node >> kind >> fill.opacity_ >> fill.from_.fX >> fill.from_.fY >>
            fill.to_.fX >> fill.to_.fY >> axis.fX >> axis.fY >> count;
        CHECK_UPDATE(input && count >= 1 && count <= 65536);
        fill.axis_ = axis;
        if (kind == "GRADIENT_LINEAR") fill.kind_ = Kind::LINEAR;
        else if (kind == "GRADIENT_RADIAL") fill.kind_ = Kind::RADIAL;
        else if (kind == "GRADIENT_ANGULAR") fill.kind_ = Kind::ANGULAR;
        else if (kind == "GRADIENT_DIAMOND") fill.kind_ = Kind::DIAMOND;
        else if (kind == "SOLID" && reference) fill.kind_ = Kind::SOLID;
        else CHECK_UPDATE(false);
        for (int i = 0; i < count; ++i) {
            GradientStop stop;
            input >> stop.position_ >> std::hex >> stop.color_ >> std::dec;
            CHECK_UPDATE(input);
            fill.stops_.push_back(stop);
        }
        if (fill.kind_ == Kind::SOLID) fill.color_ = fill.stops_.front().color_;
        ++total;
        if (!view.SetBackgroundFills(std::span(&fill, 1))) {
            if (++failed <= 10) std::fprintf(stderr, "Rejected %d %s\n", frame, node.c_str());
            CHECK_UPDATE(!reference);
            continue;
        }
        SkPixmap pixels;
        if (reference) {
            // Probe at the corresponding pixel center without allocating full-page surfaces.
            int points = 0, over = 0, peak = 0;
            input >> points;
            CHECK_UPDATE(input && points > 0 && points <= 65536);
            for (int i = 0; i < points; ++i) {
                float x = 0, y = 0;
                SkColor expected;
                input >> x >> y >> std::hex >> expected >> std::dec;
                CHECK_UPDATE(input && x >= 0 && x <= 1 && y >= 0 && y <= 1);
                canvas.clear(SK_ColorTRANSPARENT);
                canvas.save();
                canvas.translate(0.5f - 64 * x, 0.5f - 48 * y);
                view.Paint(canvas);
                canvas.restore();
                CHECK_UPDATE(surface->peekPixels(&pixels));
                const auto actual = pixels.getColor(0, 0);
                if (strip) strip->Add(view, x, y, actual, expected, frame);
                const int delta = ColorDelta(actual, expected);
                if (delta > 3) ++over;
                peak = std::max(peak, delta);
            }
            std::printf("reference,%d,%s,%s,%d,%d,%d\n", frame, node.c_str(), kind.c_str(),
                        points, over, peak);
            deviations += over;
            checked += points;
            continue;
        }
        std::array<unsigned char, 64 * 48 * 4> snapshot;
        for (int pass = 0; pass < 2; ++pass) {
            canvas.clear(SK_ColorTRANSPARENT);
            view.Paint(canvas);
            CHECK_UPDATE(surface->peekPixels(&pixels) && pixels.computeByteSize() == snapshot.size());
            if (!pass) std::memcpy(snapshot.data(), pixels.addr(), snapshot.size());
            else CHECK_UPDATE(std::memcmp(snapshot.data(), pixels.addr(), snapshot.size()) == 0);
        }
        if (batch) batch->Add(view, pixels, frame, node);
        const auto error = std::max({ReferenceError(fill, pixels, 8, 14),
                                     ReferenceError(fill, pixels, 32, 24),
                                     ReferenceError(fill, pixels, 51, 4)});
        maxError = std::max(maxError, error);
        if (error > 3 && ++mismatches <= 12) {
            std::fprintf(stderr, "Color deviation %d %s %s %d\n", frame, node.c_str(), kind.c_str(), error);
        }
    }
    if (reference) {
        if (strip) strip->Finish();
        std::printf("Reference pixels %d, outside tolerance %d\n", checked, deviations);
        CHECK_UPDATE(input.eof() && total && !failed && checked);
        return;
    }
    if (batch) batch->Finish();
    std::printf("Color checks %d positions, %d paints outside tolerance, max error %d\n",
                (total - failed) * 3, mismatches, maxError);
    std::printf("Figma paints %d, stable %d, rejected %d\n", total, total - failed, failed);
    CHECK_UPDATE(input.eof() && total && !failed && !mismatches);
}

std::shared_ptr<ElementGroup> MakePaintGrid() {
    auto grid = std::make_shared<ElementGroup>();
    for (int i = 0; i < 4096; ++i) {
        auto cell = std::make_shared<Element>();
        cell->EditLayout([i](YGNodeRef node) {
            YGNodeStyleSetPositionType(node, YGPositionTypeAbsolute);
            YGNodeStyleSetPosition(node, YGEdgeLeft, float((i % 64) * 8));
            YGNodeStyleSetPosition(node, YGEdgeTop, float((i / 64) * 8));
            YGNodeStyleSetWidth(node, 8);
            YGNodeStyleSetHeight(node, 8);
        });
        cell->SetBackground(0xff304060 + 3 * i);
        CHECK_UPDATE(grid->AddChild(std::move(cell)));
    }
    grid->Layout({512, 512});
    return grid;
}

void TestAutomaticPaint() {
    const auto grid = MakePaintGrid();
    const auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(512, 512));
    auto& canvas = *surface->getCanvas();
    SkPixmap pixels;
    CHECK_UPDATE(surface->peekPixels(&pixels));
    const auto verify = [&](int x, int y) {
        canvas.clear(SK_ColorTRANSPARENT);
        SkAutoCanvasRestore restore(&canvas, true);
        canvas.clipIRect(SkIRect::MakeXYWH(x, y, 32, 32));
        grid->Paint(canvas);
        for (int py = y; py < y + 32; ++py) {
            for (int px = x; px < x + 32; ++px) {
                CHECK_UPDATE(pixels.getColor(px, py) == 0xff304060u + 3 * (py / 8 * 64 + px / 8));
            }
        }
        CHECK_UPDATE(pixels.getColor(x - 1, y) == SK_ColorTRANSPARENT);
    };
    for (int i = 1; i <= 10; ++i) verify(i * 3, i * 11);
    const auto moved = grid->GetChildren().back();
    CHECK_UPDATE(moved->SetTransform(SkMatrix::Translate(-496, -496)));
    for (int i = 0; i < 8; ++i) {
        SkAutoCanvasRestore restore(&canvas, true);
        canvas.clipIRect(SkIRect::MakeXYWH(8, 8, 8, 8));
        grid->Paint(canvas);
        CHECK_UPDATE(pixels.getColor(10, 10) == 0xff304060u + 3 * 4095);
    }
#if !defined(XOS_UI_DISABLE_VIEW_SVG)
    SvgView svg;
    const std::string head = "<svg width='50' height='50' xmlns='http://www.w3.org/2000/svg'>";
    const std::string red = "<rect width='50' height='50' fill='red'/>";
    const std::string blue = "<rect width='50' height='50' fill='blue'/>";
    CHECK_UPDATE(svg.SetSvg(head + red + "</svg>") && !svg.IsLayerCachingEnabled());
    std::string content;
    for (int i = 0; i < 220; ++i) content += red;
    CHECK_UPDATE(svg.SetSvg(head + content + "</svg>") && svg.IsLayerCachingEnabled());
    CHECK_UPDATE(svg.SetSize({50, 50}));
    svg.Layout({50, 50});
    const auto draw = [&](float scale, SkColor expected) {
        SkAutoCanvasRestore restore(&canvas, true);
        canvas.clear(SK_ColorTRANSPARENT);
        canvas.scale(scale, scale);
        svg.Paint(canvas);
        CHECK_UPDATE(pixels.getColor(5, 5) == expected &&
                     pixels.getColor(int(50 * scale) + 1, 5) == SK_ColorTRANSPARENT);
    };
    for (const auto scale : {1.f, 1.25f, 1.5f, 1.25f, 2.f, .75f}) draw(scale, SK_ColorRED);
    CHECK_UPDATE(!svg.SetAttribute("layer-cache", "bad") && svg.IsLayerCachingEnabled());
    CHECK_UPDATE(!svg.SetSvg("<bad/>"));
    draw(1.f, SK_ColorRED);
    CHECK_UPDATE(svg.SetSvg(head + blue + "</svg>") && !svg.IsLayerCachingEnabled());
    CHECK_UPDATE(svg.SetAttribute("layer-cache", "true") && svg.IsLayerCachingEnabled());
    draw(1.f, SK_ColorBLUE);
    CHECK_UPDATE(svg.SetAttribute("layer-cache", "auto") && !svg.IsLayerCachingEnabled());
    draw(1.f, SK_ColorBLUE);
#endif
    std::puts("PASS automatic clipped drawing and scalable vector layers");
}

void BenchmarkPipeline() {
    const auto grid = MakePaintGrid();
    const auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(512, 512));
    auto& canvas = *surface->getCanvas();
    const auto partial = [&](int i) {
        SkAutoCanvasRestore restore(&canvas, true);
        canvas.clipRect(SkRect::MakeXYWH(float((i * 7) % 480), float((i * 11) % 480), 32, 32));
        grid->Paint(canvas);
    };
    for (int i = 0; i < 32; ++i) partial(i);
    Measure("clipped-grid-4096", 100, partial);
    Measure("full-grid-4096", 12, [&](int) { grid->Paint(canvas); });
#if !defined(XOS_UI_DISABLE_VIEW_LABEL)
    ElementGroup rows;
    auto status = std::make_shared<Label>("off");
    CHECK_UPDATE(status->SetSize({120, 20}) && rows.AddChild(status));
    for (int i = 0; i < 511; ++i) {
        auto child = std::make_shared<Element>();
        CHECK_UPDATE(child->SetSize({120, 20}) && rows.AddChild(child));
    }
    rows.Layout({240, 10240});
    int dirty = 0;
    Measure("fixed-label-512", 100, [&](int i) {
        status->SetText(i % 2 ? "off" : "on");
        dirty += rows.NeedsLayout({240, 10240});
        rows.Layout({240, 10240});
    });
    std::printf("fixed-label dirty layouts %d / 700\n", dirty);
#endif
#if !defined(XOS_UI_DISABLE_VIEW_TABLE_VIEW)
    {
        auto view = std::make_shared<TableView>();
        std::size_t reads = 0;
        auto rows = std::make_shared<DataModel>([&](RowId id, std::size_t col) {
            ++reads;
            return std::to_string(id) + "-" + std::to_string(col);
        });
        std::vector<TableView::Column> columns(4096, {"Column", 100});
        CHECK_UPDATE(rows->ResetRange(1'000'000) && view->SetDataModel(rows) &&
                     view->SetColumns(columns) && view->SetFrozenColumns(1));
        view->Layout({320, 180});
        view->Paint(canvas);
        const auto initial = reads;
        Measure("table-redraw-1m", 80, [&](int) { view->Paint(canvas); });
        CHECK_UPDATE(reads == initial);
        Measure("table-step-1m", 80, [&](int i) {
            view->ScrollTo(0, (i + 1) * 34.);
            view->Paint(canvas);
        });
        Measure("table-jump-1m", 60, [&](int i) {
            view->ScrollTo(i * 6000., i * 500000.);
            view->Paint(canvas);
        });
        CHECK_UPDATE(view->GetRealizedCellCount() <= 20);
    }
#endif
#if !defined(XOS_UI_DISABLE_VIEW_GRID_VIEW)
    {
        auto view = std::make_shared<GridView>();
        std::size_t reads = 0;
        auto data = std::make_shared<DataModel>([&](RowId id,std::size_t) {
            ++reads;
            return std::to_string(id);
        });
        CHECK_UPDATE(data->ResetRange(1'000'000) && view->SetDataModel(data) && view->SetItemSize(90,48));
        view->Layout({320,180});
        view->Paint(canvas);
        const auto initial = reads;
        Measure("grid-redraw-1m",80,[&](int){ view->Paint(canvas); });
        CHECK_UPDATE(reads==initial);
        Measure("grid-step-1m",80,[&](int i){
            const auto previous = reads;
            view->ScrollTo((i+1)*56.);
            view->Layout({320,180});
            view->Paint(canvas);
            CHECK_UPDATE(reads - previous <= view->GetRealizedCount());
        });
        Measure("grid-jump-1m",60,[&](int i){
            const auto previous = reads;
            view->ScrollToIndex(i*16000);
            view->Layout({320,180});
            view->Paint(canvas);
            CHECK_UPDATE(reads - previous <= view->GetRealizedCount());
        });
        Measure("grid-resize-1m",60,[&](int i){
            const auto previous = reads;
            view->Layout({i%2 ? 320.f : 450.f,180});
            view->Paint(canvas);
            CHECK_UPDATE(reads - previous <= view->GetRealizedCount());
        });
        CHECK_UPDATE(view->GetRealizedCount()<=24);
    }
#endif
#if !defined(XOS_UI_DISABLE_VIEW_TREE_TABLE_VIEW)
    {
        std::vector<TreeNode> nodes(1'000'000);
        for (std::uint32_t i = 0; i < nodes.size(); ++i)
            nodes[i] = {i, i ? 1u : 0u, !i};
        auto view = std::make_shared<TreeTableView>();
        std::size_t reads = 0;
        CHECK_UPDATE(view->SetColumns({{"Name",180}, {"Size",120}}) &&
                     view->SetNodes(nodes, [&](RowId id, std::size_t) {
                         ++reads;
                         return std::to_string(id);
                     }));
        view->Layout({320,180});
        view->Paint(canvas);
        CHECK_UPDATE(view->SetExpanded(0,false) && view->SetExpanded(0,true));
        view->Paint(canvas);
        const auto initial = reads;
        Measure("tree-table-redraw-1m", 80, [&](int) { view->Paint(canvas); });
        const auto start = allocations;
        Measure("tree-table-fold-1m", 2000, [&](int i) {
            CHECK_UPDATE(view->SetExpanded(0, (i&1) != 0));
        });
        CHECK_UPDATE(reads == initial && allocations == start);
        Measure("tree-table-jump-1m", 60, [&](int i) {
            view->ScrollTo(0, i * 500000.);
            view->Paint(canvas);
        });
        CHECK_UPDATE(view->GetRealizedCellCount() <= 12);
        // Hundreds of thousands of hidden gaps should not force a full projection.
        for (std::uint32_t i = 0; i < nodes.size(); ++i) nodes[i] = {i, i%2, false};
        CHECK_UPDATE(view->SetNodes(nodes));
        const auto before = reads;
        Measure("tree-table-gaps-1m", 2000, [&](int i) {
            CHECK_UPDATE(view->SetExpanded(128, !(i&1)));
        });
        CHECK_UPDATE(reads == before && view->GetVisibleCount() == 500000);
    }
#endif
#if !defined(XOS_UI_DISABLE_VIEW_LIST_VIEW)
    ListView list;
    CHECK_UPDATE(list.SetRowHeight(20) && list.SetItems(1000000,
        [] { return std::make_shared<Element>(); }, [](Element&, std::size_t) {}));
    list.Layout({320, 180});
    const auto scroll = [&](int i) {
        list.ScrollTo(i * 20.);
        list.Layout({320, 180});
    };
    scroll(4000);
    scroll(8000);
    Measure("list-step-1m", 600, [&](int i) { scroll(i + 100); });
    Measure("list-jump-1m", 240, [&](int i) { scroll((i + 1) * 2000); });
#endif
}

void BenchmarkUpdates() {
    {
        auto rows = std::make_shared<DataModel>();
        std::vector<RowId> ids(100'000);
        std::iota(ids.begin(), ids.end(), RowId{0});
        std::mt19937 rng(11);
        std::shuffle(ids.begin(), ids.end(), rng);
        CHECK_UPDATE(rows->Reset(ids));
        CommandHistory history(32);
        Measure("model-move-100k", 32, [&](int i) {
            CHECK_UPDATE(rows->Move(i, 1, 98765, &history));
        });
        Measure("model-select-shuffled-100k", 1000, [&](int) {
            CHECK_UPDATE(rows->Selection().SelectAll());
        });
        for (int i = 0; i < 32; ++i) CHECK_UPDATE(history.Undo());
    }
    BenchmarkPipeline();
    const auto layout = Builder::Column().Padding(8).Gap(4).Children(
        Builder::View("View").Width(100).Height(24), Builder::View("View").Grow(1));
    constexpr auto xml = "<Column padding='8' gap='4'><View width='100' height='24'/>"
                         "<View flex-grow='1'/></Column>";
    std::string error;
    CHECK_UPDATE(BuildLayout(layout, {}, error) && BuildLayoutXml(xml, {}, error));
    Measure("build-code", 2000, [&](int) { CHECK_UPDATE(BuildLayout(layout, {}, error)); });
    Measure("build-xml", 2000, [&](int) { CHECK_UPDATE(BuildLayoutXml(xml, {}, error)); });
    const auto parsed = ParseLayoutXml(xml, error);
    CHECK_UPDATE(parsed.has_value());
    Measure("build-xml-cached", 2000, [&](int) { CHECK_UPDATE(BuildLayout(*parsed, {}, error)); });

    auto root = std::make_shared<ElementGroup>();
    auto branch = root;
    for (int i = 0; i < 24; ++i) {
        auto next = std::make_shared<ElementGroup>();
        CHECK_UPDATE(branch->AddChild(next));
        branch = next;
    }
    auto target = std::make_shared<Element>();
    CHECK_UPDATE(branch->AddChild(target));
    root->Layout({640, 480});
    Measure("pending-size", 100000, [&](int i) {
        target->SetSize(SkSize::Make(32 + (i & 1), 24));
    });
    Measure("repeated-width", 100000, [&](int) { target->SetAttribute("width", "32"); });
    Measure("batch-six", 10000, [&](int) {
        CHECK_UPDATE(target->SetLayout({{"width", "32"}, {"height", "100%"}, {"margin-left", "auto"},
                                        {"align-self", "start"}, {"gap", "2%"}, {"padding", "4"}}));
    });
    constexpr auto name = "model-selection-changed";
    Measure("unobserved", 50000, [&](int) { target->EmitEvent(name, true); });
    for (int i = 0; i < 64; ++i) {
        target->AddEventListener("other-" + std::to_string(i), [](ViewEvent&) {});
    }
    int delivered = 0;
    target->AddEventListener(name, [&](ViewEvent&) { ++delivered; });
    Measure("one-of-65", 20000, [&](int) { target->EmitEvent(name, true); });
    CHECK_UPDATE(delivered == 7 * 20000);

    ElementGroup panel;
    auto fixed = std::make_shared<ElementGroup>();
    auto active = std::make_shared<Element>();
    CHECK_UPDATE(panel.AddChild(active) && panel.AddChild(fixed));
    CHECK_UPDATE(fixed->SetSize({320, 240}));
    auto probe = std::make_shared<LayoutProbe>();
    CHECK_UPDATE(fixed->AddChild(probe));
    for (int i = 0; i < 2047; ++i) {
        CHECK_UPDATE(fixed->AddChild(std::make_shared<Element>()));
    }
    panel.Layout({640, 480});
    probe->calls_ = 0;
    Measure("sibling-reflow-2048", 120, [&](int i) {
        active->SetSize({static_cast<float>(42 + (i & 1)), 32});
        panel.Layout({640, 480});
    });
    std::printf("static leaf layouts %d\n", probe->calls_);
}
}

void CheckUIModels();
void CheckUITable();
void CheckUITreeTable();
void CheckUIGrid();
void CheckCommandBars();

int main(int argc, char** argv) {
    TestUpdates();
    TestIdempotentUpdates();
    CheckUIModels();
    CheckUITable();
    CheckUITreeTable();
    CheckUIGrid();
    CheckCommandBars();
    TestEvents();
    TestTitleBars();
    TestAnimation();
    TestSimpleAnimation();
    TestAnimationUpdates();
    TestAnimationLifecycle();
    TestAutomaticPaint();
    TestTextAndImages();
    TestCompositing();
    TestFills();
    if (argc >= 2 && std::string_view(argv[1]) == "--parity") {
        using XOS::UI::BackendKind;
        const std::string_view option = argc >= 3 ? argv[2] : "";
        const auto backend = option == "--x11" ? BackendKind::X11
                           : option == "--wayland" ? BackendKind::WAYLAND : BackendKind::AUTOMATIC;
        const int start = backend == BackendKind::AUTOMATIC ? 2 : 3;
        if (argc <= start + 2 && (start == 3 || !option.starts_with("--"))) {
            RunRenderParity(backend, [&](SkCanvas& gpu) {
                if (argc > start) ReplayFills(argv[start], false, &gpu);
                if (argc > start + 1) ReplayFills(argv[start + 1], true, &gpu);
            });
            return 0;
        }
    }
    if (argc == 3 && std::string_view(argv[1]) == "--reference") {
        ReplayFills(argv[2], true);
        return 0;
    }
    if (argc == 3 && std::string_view(argv[1]) == "--figma") {
        ReplayFills(argv[2]);
    } else if (argc == 2 && std::string_view(argv[1]) == "--benchmark") {
        BenchmarkUpdates();
    } else if (argc != 1) {
        std::fprintf(stderr, "Usage: ui_update_tests [--benchmark | --figma probes | "
                             "--reference points | --parity [--x11|--wayland] [probes [points]] ]\n");
        return 1;
    }
    std::puts("UI update checks passed");
}
