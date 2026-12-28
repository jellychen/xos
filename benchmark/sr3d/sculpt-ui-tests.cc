/**
 * @file sculpt-ui-tests.cc
 * @brief Exercise the mounted sculpt controls and per-window action dispatch without a GPU.
 */
#include "app/sr3d/components/act/aio/m.h"
#include "app/sr3d/components/module/base/preview-peek.h"
#include "app/sr3d/components/module/status-bar/v.h"
#include "app/sr3d/components/module/brush-adjust/v.h"
#include "app/sr3d/components/module/brush-rail/m.h"
#include "app/sr3d/model/sculpt-tip.h"
#include "app/sr3d/components/module/brush-rail/v.h"
#include "components/ui/view/controller/basic/text-field.h"
#include "app/sr3d/components/module/sculpt-slots/v.h"
#include "app/sr3d/event/brush-preview.h"
#include "common/thread/run-loop.h"
#include "components/nerion/scene/geometry.h"
#include "components/ui/backend/key-event.h"
#include "components/ui/backend/text-input-event.h"
#include "components/ui/backend/unicode.h"
#include "components/ui/backend/pointer-event.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkSurface.h"

#include <iostream>
#include <stdexcept>

namespace XOS::Sr3d::Detail {

/**
 * @brief Resolve the same SVG files and languages as the application.
 * @return Directory configured by the test target.
 */
std::filesystem::path FindAssets() {
    return SR3D_TEST_ASSETS;
}

namespace {

/**
 * @brief Preserve checks on optimized builds.
 * @param valid Condition to verify.
 * @param detail Name of the failed gesture or control.
 * @throws std::runtime_error If a control fails its interaction contract.
 */
void Check(bool valid, Key detail) {
    if (!valid) {
        throw std::runtime_error(std::string(detail));
    }
}

/**
 * @brief Feed local button events directly to native elements without system input.
 */
class Contact final : public UI::Element {
public:

    /**
     * @brief Click the center of a mounted control.
     * @param element Active button with measured bounds.
     * @throws std::runtime_error If either half of the click was lost.
     */
    static void Click(UI::Element& element) {
        UI::PointerEvent event;
        event.x_ = element.GetBounds().width() / 2;
        event.y_ = element.GetBounds().height() / 2;
        for (const auto type : {UI::PointerEvent::Type::DOWN, UI::PointerEvent::Type::UP}) {
            event.type_ = type;
            Check((element.*(&Contact::OnPointer))(event), "Pointer not consumed");
        }
    }
};

/**
 * @brief Exercise committed input through the same event as the native text client.
 */
class TextContact final : public UI::TextField {
public:

    /**
     * @brief Type a query and require the field to consume it.
     * @param field Mounted search editor.
     * @param query UTF-8 brush name.
     * @throws std::runtime_error If the editor refuses the committed text.
     */
    static void Type(UI::TextField& field, std::string_view query) {
        UI::TextInputEvent input;
        input.type_ = UI::TextInputEvent::Type::COMMIT;
        input.text_ = UI::Detail::ToUtf16(query);
        Check((field.*(&TextContact::OnTextInput))(input), "Brush search input");
    }
};

/**
 * @brief Test keyboard and pen transitions as one reversible edit.
 * @param events Synchronous window-local channel.
 * @throws std::runtime_error On a missed preview or an unexpected command.
 */
void CheckDial(const std::shared_ptr<WindowEvents>& events) {
    /*
     * Observe document changes separately from transient previews.
     */
    int          calls    = 0;
    int          value    = 0;
    Command      action   = Command::MODE;
    auto         commands = ListenActions(*events, [&](Command name, int result) {
        ++calls;
        action = name;
        value  = result;
    });
    BrushPreview preview{};
    auto frames     = events->Subscribe<BrushPreview>([&](const BrushPreview& p) { preview = p; });
    auto dial       = std::make_shared<BrushAdjust>(events);
    const auto move = [&](float x) {
        UI::PointerEvent event;
        event.x_ = x;
        event.y_ = 280;
        dial->Pointer(UI::Window::PointerPhase::INPUT, event);
    };
    const auto press = [&](unsigned symbol, bool down = true) {
        UI::KeyEvent key;
        key.symbol_  = symbol;
        key.pressed_ = down;
        Check(dial->HandleKey(key), "Key escaped adjustment");
    };
    const auto begin = [&](bool strength) {
        move(420);
        dial->Begin(SkRect::MakeXYWH(8, 96, 900, 600), 72, 35, strength, false);
        Check(preview.active_, "Dial missing");
    };

    /*
     * Small pen noise must not overwrite typed values. Deliberate motion resumes
     * from the last nudge and dismissing the dial restores the actual cursor.
     */
    begin(false);
    press('f', false);
    press('4');
    press('2');
    move(422);
    Check(preview.value_ == 42, "Pen jitter after typing");
    press(0xf703);
    press(0xff52);
    Check(preview.value_ == 48, "Nudge typed radius");
    move(432);
    Check(preview.value_ == 53, "Resume typed drag");
    press(13);
    Check(!preview.active_ && preview.x_ == 424 && preview.y_ == 184, "Cursor restoration");
    Check(calls == 1 && value == 53 && action == Command::BRUSH_RADIUS, "Single radius edit");

    /*
     * Test limits, cancellation and precision dragging without a parameter reset.
     */
    begin(true);
    press('f', false);
    press('9');
    press('9');
    press('9');
    press(0xff51);
    Check(preview.value_ == 99, "Reverse from clamped strength");
    press(27);
    Check(!preview.active_ && preview.value_ == 35 && calls == 1, "Cancel preview");
    begin(true);
    move(460);
    press(0xffe1);
    move(500);
    press(0xffe1, false);
    press('f', false);
    Check(
        !preview.active_ && calls == 2 && value == 50 && action == Command::BRUSH_STRENGTH,
        "Release fine strength drag");
    begin(false);
    move(429);
    dial->Cancel(true);
    Check(!preview.active_ && preview.x_ < 0 && calls == 2, "Lost focus");
    begin(false);
    press('f', false);
    press('5');
    press('0');
    press(8);
    press('7');
    press(0xff54);
    press(13);
    Check(calls == 3 && value == 52, "Backspace and nudge");
}

/**
 * @brief Mount and paint one region of a real sculpt workspace.
 * @param node Slot supplied by the sculpt modules.
 * @param width Logical width in pixels.
 * @param height Available layout height.
 * @param canvas Reusable raster target.
 * @return Measured native component tree.
 * @throws std::runtime_error If the region cannot be mounted.
 */
std::shared_ptr<UI::ElementGroup> Mount(Node node, float width, float height, SkCanvas& canvas) {
    std::string error;
    auto        root =
        std::dynamic_pointer_cast<UI::ElementGroup>(UI::BuildLayout(node.Width(width), {}, error));
    Check(bool(root), error);
    root->Layout(SkSize::Make(width, height));
    canvas.clear(SK_ColorTRANSPARENT);
    root->Paint(canvas);
    return root;
}

/**
 * @brief Check temporary remesh comparison without changing document history.
 * @param state A copy of the sculpt workspace.
 * @param send Window action publisher.
 * @param canvas Reusable raster target.
 * @throws std::runtime_error If a gesture leaks or the comparison controls are missing.
 */
void CheckPreview(State state, const Dispatch& send, SkCanvas& canvas) {
    PreviewPeek peek;
    Check(!peek.Begin(state), "No preview");
    state.preview_ = std::make_shared<MeshVersion>();
    Check(peek.Begin(state) && !peek.Begin(state), "Ignore comparison key repeat");
    state.preview_original_ = true;
    Check(peek.End(state) && !peek.End(state), "Release comparison once");
    Check(!peek.Begin(state) && !peek.End(state), "Preserve manual source selection");
    state.preview_original_ = false;
    Check(peek.Begin(state), "Second comparison");
    const auto previous     = state.preview_;
    auto       candidate    = std::make_shared<MeshVersion>();
    candidate->display_     = std::make_shared<Nerion::Geometry>();
    state.preview_          = candidate;
    state.preview_original_ = true;
    Check(previous != state.preview_ && !peek.End(state), "Keep replacement preview");
    for (const int width : {460, 1024}) {
        state.edit_width_ = width;
        Slots slots;
        MountSculpt(slots, state, send);
        Check(!slots.tools_, "Hide brushes while reviewing");
        auto header = Mount(slots.header_, width, 42, canvas);
        Check(
            header->FindViewById("compare-source") && header->FindViewById("compare-result"),
            "Remesh comparison tabs");
        auto bar  = Mount(StatusBar(state), width, 32, canvas);
        auto hint = bar->FindViewById("preview-compare-hint");
        Check(hint && hint->GetBounds().width() > 0, "Space comparison hint");
    }
    state.mode_ = Mode::OBJECT;
    Check(!PreviewPeek::Available(state), "Do not claim unrelated previews");
    state.repair_workspace_ = true;
    Check(PreviewPeek::Available(state), "Repair comparison");
}

/**
 * @brief Verify both toolbar breakpoints and dispatch each tool through its actual button.
 * @param events Window under test.
 * @param canvas Reusable raster target.
 * @throws std::runtime_error If a tool or region fails validation.
 */
void CheckShelf(const std::shared_ptr<WindowEvents>& events, SkCanvas& canvas) {
    AioModel model;
    model.Apply(Command::MODE, int(Mode::SCULPT));
    auto commands =
        ListenActions(*events, [&](Command name, int value) { model.Apply(name, value); });
    const auto publish = ActionPublisher(events);
    CheckPreview(model.Get(), publish, canvas);
    const auto draw = SculptTip::For(SculptTool::DRAW, 55);
    Check(
        std::abs(draw.half_ - .5f) < .001f &&
            SculptTip::For(SculptTool::DRAW, 80).half_ < draw.half_ &&
            SculptTip::For(SculptTool::PAINT_HARD, 55).half_ > .89f &&
            SculptTip::For(SculptTool::DRAW_SHARP, 55).half_ < .16f &&
            SculptTip::For(SculptTool::PAINT_SQUARE, 55).aspect_ == .7f &&
            SculptTip::For(SculptTool::CLAY_STRIPS, 55).follows_,
        "Sculpt tip profiles");
    for (auto tool : kBrushes) {
        for (int falloff : {-1, 0, 55, 100, 101}) {
            const auto tip = SculptTip::For(tool, falloff);
            Check(tip.half_ >= 0 && tip.half_ <= 1, "Finite contour");
        }
    }
    int   picked    = -1;
    auto  shelf     = std::make_shared<BrushShelf>([&](Command action, int id) {
        Check(action == Command::BRUSH, "Brush library dispatched unrelated command");
        picked = id;
    });
    State snapshot  = model.Get();
    snapshot.brush_ = 6;
    auto open       = [&] {
        shelf->Open(snapshot, SkRect::MakeWH(1000, 720), {980, 700});
        shelf->Layout(SkSize::Make(1000, 720));
        Check(shelf->IsVisible(), "Open brush library");
        return std::dynamic_pointer_cast<UI::TextField>(shelf->FindViewById("brush-find"));
    };
    auto field = open();
    Check(field && shelf->FindViewById("shelf-brush-6"), "Active brush group");
    const auto key = [&](uint32_t symbol) {
        return shelf->HandleKey({.symbol_ = symbol, .pressed_ = true});
    };
    TextContact::Type(*field, "TwIsT");
    Check(bool(shelf->FindViewById("shelf-brush-36")), "Search English in every language");
    Check(key(27) && !shelf->IsVisible() && picked == -1, "Cancel without selection");
    field = open();
    Check(bool(field), "Reopen brush field");
    TextContact::Type(*field, Translate("@brush37"));
    Check(bool(shelf->FindViewById("shelf-brush-37")), "Search native brush name");
    Check(key(13) && picked == 37 && !shelf->IsVisible(), "Enter selects mask");
    for (int tab = 0; tab < 6; ++tab) {
        open();
        auto group = shelf->FindViewById("shelf-tab-" + std::to_string(tab));
        Check(bool(group), "Missing shelf tab");
        Contact::Click(*group);
        shelf->Layout(SkSize::Make(1000, 720));
        int from = tab ? kGroupStarts[tab - 1] : 0,
            to   = tab == 5 ? int(kBrushes.size()) : kGroupStarts[tab];
        for (int i = from; i < to; ++i) {
            auto item = shelf->FindViewById("shelf-brush-" + std::to_string(kBrushOrder[i]));
            Check(item && item->GetBounds().width() > 0, "Reachable brush item");
        }
        shelf->Close();
    }
    for (const int width : {460, 1024}) {
        /*
         * Each click must reach the window before the next layout reads the tool.
         */
        const float panel = width == 460 ? 266 : 312;
        for (const int index : kBrushOrder) {
            State state       = model.Get();
            state.animate_    = false;
            state.edit_width_ = width;
            Slots before;
            MountSculpt(before, state, publish);
            Check(before.tools_.has_value(), "Missing brush rail");
            auto       tools  = Mount(*before.tools_, 56, 550, canvas);
            const auto id     = "sculpt-brush-" + std::to_string(index);
            auto       button = tools->FindViewById(id);
            Check(button && button->IsEnabled() && button->GetBounds().width() > 0, id);
            Contact::Click(*button);
            Check(model.Get().brush_ == index, id);
            state             = model.Get();
            state.animate_    = false;
            state.edit_width_ = width;
            Slots slots;
            MountSculpt(slots, state, publish);
            Check(slots.footer_.has_value(), "Missing footer");
            auto header     = Mount(slots.header_, width, 42, canvas);
            auto properties = Mount(slots.properties_, panel, 1800, canvas);
            auto footer     = Mount(*slots.footer_, panel, 44, canvas);
            for (const auto key : {"quick-mask", "quick-paint", "quick-group"}) {
                Check(bool(header->FindViewById(key)) != bool(properties->FindViewById(key)), key);
            }
            for (const auto key :
                 {"sculpt-matcap", "sculpt-resolution-0", "preview-remesh", "brush-settings"}) {
                Check(bool(properties->FindViewById(key)), key);
            }
            /*
             * Verify that switching toolbar breakpoints moves the mirror controls
             * without sharing toggles between axes or changing the selected tool.
             */
            if (index == 6) {
                for (int axis = 0; axis < 3; ++axis) {
                    const auto key    = "mirror-" + std::to_string(axis);
                    auto       toggle = header->FindViewById(key);
                    if (!toggle) {
                        toggle = properties->FindViewById(key);
                    }
                    Check(bool(toggle), key);
                    const int original = model.Get().symmetry_;
                    Contact::Click(*toggle);
                    Check(model.Get().symmetry_ == (original ^ (1 << axis)), "Mirror on");
                    Contact::Click(*toggle);
                    Check(model.Get().symmetry_ == original, "Mirror off");
                }
            }
            const bool rim  = index == 26 || index == 50 || index == 62;
            auto       hint = properties->FindViewById("brush-gesture");
            Check(
                bool(hint) == (rim || index == 36 || index == 24 || index == 25 || index == 30),
                "Unexpected gesture hint");
            if (rim) {
                state.lock_boundary_ = true;
                Slots locked;
                MountSculpt(locked, state, publish);
                auto panelRoot = Mount(locked.properties_, panel, 1800, canvas);
                auto warning   = panelRoot->FindViewById("brush-gesture");
                Check(warning && warning->GetBounds().height() > 0, "Locked rim feedback");
            }
            if (index == 37) {
                Check(bool(properties->FindViewById("mask-switch")), "Mask");
                for (int shape = 1; shape <= 3; ++shape) {
                    state.mask_shape_   = shape;
                    state.mask_through_ = shape == 2;
                    Slots projected;
                    MountSculpt(projected, state, publish);
                    auto region = Mount(projected.properties_, panel, 1800, canvas);
                    Check(
                        region->FindViewById("mask-switch") &&
                            !region->FindViewById("brush-settings"),
                        "Projected mask inspector");
                }
                const int prior = model.Get().return_brush_;
                Contact::Click(*properties->FindViewById("mask-switch"));
                Check(model.Get().brush_ == prior, "Return from masking");
            }
            if (index == 38) {
                Check(bool(properties->FindViewById("sculpt-groups")), "Groups");
            }
            if (state.PaintBrush()) {
                Check(bool(properties->FindViewById("sculpt-paint")), "Paint");
            }
            for (const auto key : {"finish-sculpt", "finish-check"}) {
                Check(bool(footer->FindViewById(key)), key);
            }
        }
    }
}
}
}

/**
 * @brief Run mounted sculpt controls across all interface languages.
 * @return Zero on success.
 */
int main() {
    using namespace XOS::Sr3d::Detail;
    try {
        XOS::Common::RunLoop loop(32);
        auto                 events  = std::make_shared<WindowEvents>(loop.GetTaskRunner());
        auto                 surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(1024, 1800));
        Check(bool(surface), "Test surface");
        for (const auto language : {"zh", "zh-Hant", "en", "de", "ja", "ko", "es", "it", "fr"}) {
            Check(SetLanguage(language), language);
            CheckDial(events);
            CheckShelf(events, *surface->getCanvas());
            std::cout << language << " " << 2 * kBrushOrder.size() << " brush layouts passed\n";
        }
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
