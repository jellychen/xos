/**
 * @file menu-tests.cc
 * @brief Exercise native toolbar layout, the window action bus and the mounted menu rows.
 */

#include "app/sr3d/components/act/aio/m.h"
#include "app/sr3d/components/module/base/toolbar-menu.h"
#include "app/sr3d/components/module/edit-header/v.h"
#include "app/sr3d/components/module/edit-picking/v.h"
#include "app/sr3d/model/topology.h"
#include "app/sr3d/components/module/camera-settings/v.h"
#include "app/sr3d/event/lens-edit.h"
#include "app/sr3d/components/module/menu-layer/v.h"
#include "app/sr3d/components/module/object-header/v.h"
#include "app/sr3d/components/module/render-header/v.h"
#include "app/sr3d/components/module/title-bar/v.h"
#include "app/sr3d/components/module/surface/v.h"
#include "app/sr3d/components/module/surface/contact-dial-paint.h"
#include "app/sr3d/components/module/surface/panel.h"
#include "app/sr3d/components/module/transform-field/v.h"
#include "app/sr3d/components/module/surface/shortcuts.h"
#include "app/sr3d/components/module/dashboard/m.h"
#include "app/sr3d/components/module/dashboard/c.h"
#include "app/sr3d/components/module/navigation/v.h"
#include "app/sr3d/event/navigation.h"
#include "app/sr3d/components/module/surface/tools.h"
#include "app/sr3d/components/module/surface/palette.h"
#include "app/sr3d/model/surface/inspection-map.h"
#include "app/sr3d/components/res/languages.h"
#include "app/sr3d/event/action.h"
#include "app/sr3d/historical/items/document.h"
#include "common/thread/run-loop.h"
#include "components/ui/backend/pointer-event.h"
#include "components/ui/view/controller/basic/button.h"

#include "include/core/SkCanvas.h"
#include "include/core/SkSurface.h"
#include "include/core/SkVertices.h"
#include "components/nerion/renderable/control-paths.h"
#include "components/nerion/scene/geometry.h"
#include "components/nerion/utils/write-png.h"
#include <array>
#include <cmath>
#include <iostream>
#include <stdexcept>

namespace XOS::Sr3d::Detail {

/**
 * @brief Use the production strings and SVGs from the checkout for this standalone target.
 * @return Directory configured by the benchmark build.
 */
std::filesystem::path FindAssets() {
    return SR3D_TEST_ASSETS;
}

namespace {

/**
 * @brief Keep release-build assertions active.
 * @param ok Result of the check.
 * @param message Failure detail for the test runner.
 */
void Check(bool ok, Key message) {
    if (!ok) {
        throw std::runtime_error(std::string(message));
    }
}

/**
 * @brief Exercise the native pointer state machine without opening a platform window.
 */
class Pointer final : public UI::Element {
public:

    /**
     * @brief Press and release at the center of a mounted control.
     * @param target Native element in its own coordinate system.
     */
    static void Click(UI::Element& target, float x = .5f, float y = .5f) {
        UI::PointerEvent event;
        event.button_ = UI::PointerEvent::Button::PRIMARY;
        event.x_      = target.GetBounds().width() * x;
        event.y_      = target.GetBounds().height() * y;
        for (const auto type : {UI::PointerEvent::Type::DOWN, UI::PointerEvent::Type::UP}) {
            event.type_ = type;
            Check((target.*(&Pointer::OnPointer))(event), "button did not handle pointer");
        }
    }

    static void Sample(UI::Element& target, UI::PointerEvent::Type type, float x) {
        UI::PointerEvent e;
        e.button_ = UI::PointerEvent::Button::PRIMARY;
        e.x_ = x;
        e.y_ = 10;
        e.type_ = type;
        Check((target.*(&Pointer::OnPointer))(e), "surface scrub sample not handled");
    }

    static void Scrub(UI::Element& target, bool fine, bool cancel) {
        using Type = UI::PointerEvent::Type;
        UI::PointerEvent event;
        event.button_           = UI::PointerEvent::Button::PRIMARY;
        event.extend_selection_ = fine;
        event.x_ = event.y_ = 10;
        for (auto type : {Type::DOWN, Type::MOVE, cancel ? Type::CANCEL : Type::UP}) {
            event.type_ = type;
            Check((target.*(&Pointer::OnPointer))(event), "scrub not handled");
            event.x_ = 30;
        }
    }

    static void Drag(const UI::Element::PointerHandler& drag, bool cancel) {
        using Type = UI::PointerEvent::Type;
        UI::PointerEvent event;
        event.button_ = UI::PointerEvent::Button::PRIMARY;
        event.x_ = event.y_ = 10;
        for (auto type : {Type::DOWN, Type::MOVE, cancel ? Type::CANCEL : Type::UP}) {
            event.type_ = type;
            Check(drag(event), "panel drag not handled");
            event.x_ = 6000;
            event.y_ = -3000;
        }
    }
};

/**
 * @brief Resolve native measurements after the declarative tree is built.
 * @param content Toolbar or popup layer.
 * @param width Window width in logical points.
 * @return Measured tree with the same root as the application shell.
 */
[[nodiscard]] std::shared_ptr<UI::ElementGroup> Mount(const Node& content, float width) {
    std::string error;
    auto        root = UI::BuildLayout(Build::Column().Children(content), {}, error);
    Check(bool(root), error);
    root->Layout(SkSize::Make(width, 800));
    return std::static_pointer_cast<UI::ElementGroup>(root);
}

/**
 * @brief Accumulate nested rows in window coordinates.
 * @param element Native control or menu panel.
 * @return Rectangle relative to the mounted root.
 */
[[nodiscard]] SkRect Bounds(const UI::Element& element) {
    auto rect = element.GetBounds();
    for (auto* node = element.GetParent(); node; node = node->GetParent()) {
        rect.offset(node->GetBounds().left(), node->GetBounds().top());
    }
    return rect;
}

/** @brief Axis projection updates must not detach the node holding the pointer. */
void CheckOrbitCapture(const std::shared_ptr<WindowEvents>& events, const Dispatch& send) {
    State state;
    state.mode_ = Mode::EDIT;
    const auto root = Mount(Build::Column().Children(
        Build::Column().Id("canvas-input").Height(200), Navigation(state, send)), 660);
    const auto canvas = root->FindViewById("canvas-input");
    const auto dock = root->FindViewById("projection-slot");
    Check(canvas && dock && Bounds(*dock).width() > 80, "Projection dock missing");
    const float width = Bounds(*dock).width();
    CameraController controller(events, *root);
    OrbitPose pose;
    auto binding = events->Subscribe<CameraChanged>([&](const CameraChanged& event) {
        const bool changed = bool(pose.axis_view_) != event.StandardView();
        pose = event.Read();
        if (changed) {
            RefreshProjectionButtons(*root, !event.StandardView(), send);
            root->Layout(SkSize::Make(660, 800));
            Check(root->FindViewById("canvas-input") == canvas &&
                      root->FindViewById("projection-slot") == dock &&
                      std::abs(Bounds(*dock).width() - width) < .1f,
                  "Projection change replaced canvas input or moved the dock");
        }
    });
    const NavigationChanged policy{.enabled_ = true, .animate_ = false,
                                   .reset_history_ = false, .standard_views_ = true};
    events->Publish(policy);
    using Event = UI::PointerEvent;
    for (int axis : {1, -1, 2, -2, 3, -3}) {
        for (bool control : {false, true}) {
            send(Command::VIEW_DIRECTION, axis);
            Check(pose.axis_view_ == axis, "Axis snap missed target");
            Event pointer;
            pointer.control_ = control;
            pointer.button_ = control ? Event::Button::PRIMARY : Event::Button::SECONDARY;
            pointer.type_ = Event::Type::DOWN;
            const auto size = SkSize::Make(660, 200);
            Check(controller.Pointer(pointer, size), "Orbit press");
            pointer.type_ = Event::Type::MOVE;
            for (float x : {12.f, 65.f, 0.f, -45.f}) {
                pointer.x_ = x;
                const auto previous = pose;
                Check(controller.Pointer(pointer, size) && controller.PointerDown() &&
                          !pose.axis_view_ && previous != pose, "Lost orbit during projection");
                events->Publish(policy);
            }
            pointer.type_ = Event::Type::UP;
            Check(controller.Pointer(pointer, size) && !controller.PointerDown(), "Orbit release");
        }
    }
}

/**
 * @brief Check the visible row and reserve space for the fixed history controls.
 * @param state Document, including any optional light guides.
 * @param width Width of the entire app window.
 * @param send Event sink retained by the controls.
 * @return Toolbar for subsequent clicks.
 */
[[nodiscard]] auto Toolbar(const State& state, float width, const Dispatch& send) {
    auto display        = state;
    display.edit_width_ = ToolbarWidth(width);
    auto       root     = Mount(TitleBar(display, send, ObjectHeader(display, send), width), width);
    const auto mode     = root->FindViewById("mode-selector");
    Check(bool(mode), "missing mode selector");
    const auto start = Bounds(*mode);
    float      right = start.right();
    for (const auto* id :
         {"import",
          "add",
          "add-text",
          "add-light",
          "select-objects",
          "place-on-bed",
          "placement-options",
          "snap-mm",
          "history-undo"}) {
        auto button = std::dynamic_pointer_cast<UI::Button>(root->FindViewById(id));
        Check(bool(button), id);
        const auto bounds = Bounds(*button);
        Check(bounds.left() >= right && bounds.width() >= 20, "overlap or collapsed target");
        Check(std::abs(bounds.centerY() - start.centerY()) <= .5f, "toolbar baseline");
        Check(bounds.height() == 30 && button->GetFontSize() == kBodySize, "toolbar scale");
        const float expected = Key(id) == "placement-options" ? 12.f : 16.f;
        Check(button->GetIconSize() == expected, "toolbar icon scale");
        right = bounds.right();
    }
    const auto output = root->FindViewById("export");
    Check(output && Bounds(*output).right() <= width, "export beyond window");
    return root;
}

void Rows(UI::Element& element, std::vector<UI::Button*>& rows);

/**
 * @brief Domain switches and paging leave both ends of the editing toolbar fixed.
 * @param width Logical window width including document controls.
 * @param send Existing window dispatcher.
 */
void CheckEditAnchors(float width, const Dispatch& send) {
    State state;
    state.mode_       = Mode::EDIT;
    state.edit_width_ = ToolbarWidth(width);
    std::array<float, 4> anchors{};
    for (int domain = 0; domain < 3; ++domain) {
        state.selection_  = domain;
        state.operation_  = -1;
        const auto mirror = Mount(TitleBar(state, send, EditHeader(state, send), width), width);
        const auto more   = mirror->FindViewById("mirror-tolerance-more");
        const auto undo   = mirror->FindViewById("history-undo");
        Check(
            more && undo && Bounds(*more).right() <= Bounds(*undo).left(),
            "Mirror toolbar overlaps history");
        for (int page : {0, 1, 32}) {
            state.operation_ = page;
            const auto root  = Mount(TitleBar(state, send, EditHeader(state, send), width), width);
            const auto history = root->FindViewById("history-undo");
            Check(bool(history), "Missing undo");
            Check(!root->FindViewById("tip-@meshXray") && !root->FindViewById("tip-@nextTools") &&
                  !root->FindViewById("tip-@previousTools"), "Obsolete mesh toolbar action");
            if (page == 0 && domain == 1 && width == 960.f) {
                AioModel menu;
                auto selected = state;
                selected.parts_ = {1};
                menu.Restore(selected);
                bool removed = false;
                const Dispatch action = [&](Command command, int value) {
                    if (command == Command::MESH_ACTION) {
                        removed = value == static_cast<int>(MeshAction::REMOVE);
                    } else {
                        menu.Apply(command, value);
                    }
                };
                const auto bar = Mount(TitleBar(state, action, EditHeader(state, action), width), width);
                const auto more = bar->FindViewById("tip-@cadMore");
                Check(bool(more), "Missing edit overflow trigger");
                Pointer::Click(*more);
                Check(menu.Get().menu_ == Menu::EDIT_MORE, "Overflow did not open");
                const auto panel = Mount(MenuLayer(menu.Get(), action, width, 640, Bounds(*more).left()), width);
                const auto list = panel->FindViewById("edit-overflow");
                Check(list && Bounds(*list).width() > 60 && Bounds(*list).right() <= width &&
                      Bounds(*list).bottom() <= 640, "Edit overflow bounds");
                Check(!bar->FindViewById("tip-@meshDelete"), "Delete duplicated");
                std::vector<UI::Button*> actions;
                Rows(*list, actions);
                Check(!actions.empty(), "Overflow contains no actions");
                Pointer::Click(*actions.back());
                Check(removed, "Overflow delete command was not dispatched");
            }
            if (width == 1600.f) Check(!root->FindViewById("tip-@cadMore"), "Redundant overflow");
            float right = 0;
            int   index = 0;
            for (auto id :
                 {"tip-@meshAll", "tip-@meshInvert", "tip-@deselectAll", "tip-@meshMirror"}) {
                const auto item = root->FindViewById(id);
                Check(bool(item), id);
                const auto rect = Bounds(*item);
                Check(rect.left() >= right && rect.width() >= 28, "Collapsed edit action");
                right = rect.right();
                if (domain == 0 && page == 0) {
                    anchors[index] = rect.left();
                }
                Check(std::abs(rect.left() - anchors[index++]) <= .5f, "Edit anchor moved");
            }
            if (page == 0 && state.edit_width_ >= 1000) {
                for (auto id : {"tip-@meshMove", "tip-@meshOffset"}) {
                    Check(!root->FindViewById(id), id);
                }
                const auto checkOrder = [&](std::initializer_list<const char*> ids) {
                    float end = 0;
                    for (auto id : ids) {
                        const auto tool = root->FindViewById(id);
                        Check(tool && Bounds(*tool).left() >= end, id);
                        end = Bounds(*tool).right();
                    }
                };
                if (domain == 0) {
                    checkOrder({"tip-@bevel", "tip-@merge", "tip-@join", "tip-@meshBoundary",
                                "tip-@meshLinked", "tip-@meshPath", "tip-@meshGrow",
                                "tip-@meshShrink", "tip-@meshDelete"});
                } else if (domain == 1) {
                    checkOrder({"tip-@meshLoop", "tip-@bevel", "tip-@edgeRound", "tip-@loop",
                                "tip-@split", "tip-edge-boundary", "tip-@dissolve",
                                "tip-@meshBridge", "tip-@meshFlip", "tip-@meshCoplanar",
                                "tip-@meshCollapse", "tip-@meshBoundary", "tip-@meshLinked",
                                "tip-@meshPath", "tip-@meshGrow", "tip-@meshShrink",
                                "tip-@meshDelete"});
                } else {
                    checkOrder({"tip-@inset", "tip-@extrude", "tip-@merge", "tip-@meshCenter",
                                "tip-@meshPlanar", "tip-@meshCircle", "tip-@meshTriangulate",
                                "tip-@meshCollapse", "tip-@meshSolid", "tip-@extract",
                                "tip-@meshBoundary", "tip-@meshLinked", "tip-@meshPath",
                                "tip-@meshGrow", "tip-@meshShrink", "tip-@meshDelete"});
                }
            }
            Check(right <= Bounds(*history).left(), "Edit toolbar overlaps history");
        }
    }
    state.operation_ = 0;
    AioModel tool;
    tool.Restore(state);
    tool.Apply(Command::MESH_HANDLE, static_cast<int>(MeshHandle::KNIFE));
    Check(tool.Get().handle_tool_ == MeshHandle::KNIFE, "Knife requires no preselection");
    tool.Apply(Command::KNIFE_SHAPE, 2);
    tool.Apply(Command::KNIFE_SIDES, 1);
    tool.Apply(Command::KNIFE_SHAPE, 1);
    tool.Apply(Command::KNIFE_SIDES, -1);
    state = tool.Get();
    Check(state.knife_sides_ == 7 && state.knife_segments_ == 44, "Shared contour settings");
    tool.Apply(Command::VERTEX, 0);
    Check(tool.Get().handle_tool_ == MeshHandle::NONE, "Knife survived domain change");
    const auto knife = Mount(TitleBar(state, send, EditHeader(state, send), width), width);
    for (auto id : {"tip-@freeKnife", "tip-@knifeBack", "tip-@cadCircle", "tip-@cadPolygon"}) {
        Check(bool(knife->FindViewById(id)), id);
    }
    Check(!knife->FindViewById("tip-@knifeThrough") && !knife->FindViewById("tip-@meshXray"),
          "Picking control still in toolbar");
    for (auto handle : {MeshHandle::KNIFE, MeshHandle::NONE}) {
        state.handle_tool_ = handle;
        tool.Restore(state);
        const Dispatch toggle = [&](Command action, int value) { tool.Apply(action, value); };
        for (bool enabled : {false, true}) {
            const auto cell = Mount(EditPicking(tool.Get(), toggle), 246);
            const auto button = cell->FindViewById("tip-@meshXray");
            const auto domain = cell->FindViewById("edit-domain");
            Check(domain && button && Bounds(*button).width() >= 246 - 2 * kPanelInset &&
                      Bounds(*button).top() >= Bounds(*domain).bottom(),
                  "Picking hit area overlaps selection or misses switch");
            Pointer::Click(*button);
            Check(tool.Get().pick_through_ != enabled && tool.Get().handle_tool_ == handle,
                  "Picking switch changed the active tool");
        }
    }
    Check(!knife->FindViewById("tip-@extrude"), "Face action leaked into knife");
}

/**
 * @brief Gather only clickable rows below the menu, excluding the outside dismissal layer.
 * @param element Current subtree.
 * @param rows Buttons in visual order.
 */
void Rows(UI::Element& element, std::vector<UI::Button*>& rows) {
    if (auto* button = dynamic_cast<UI::Button*>(&element)) {
        rows.push_back(button);
    } else if (auto* group = dynamic_cast<UI::ElementGroup*>(&element)) {
        for (const auto& child : group->GetChildren()) {
            Rows(*child, rows);
        }
    }
}

/**
 * @brief Exercise all insertion variants and ensure the two sources never cross.
 * @param events Window-local channel with synchronous UI-thread delivery.
 * @param proof Optional PNG path for the four mounted surface command cards.
 */
void CheckRoutes(const std::shared_ptr<WindowEvents>& events, const char* proof, const char* rectangles,
                 const char* knots, const char* chains, const char* offsets, const char* rebuild) {
    AioModel    model;
    const auto  send         = ActionPublisher(events);
    bool        surface      = false;
    auto        subscription = ListenActions(*events, [&](Command command, int value) {
        if (command == Command::SURFACE_NEW) {
            surface = true;
        } else {
            model.Apply(command, value);
        }
    });
    const auto& state        = model.Get();
    for (const bool shape : {true, false}) {
        const auto* id    = shape ? "add" : "add-light";
        const auto  count = shape ? 8 : 4;
        for (int index = 0; index < count; ++index) {
            const float width   = index % 2 ? 960 : 1600;
            const auto  before  = state.objects_.size();
            const auto  lamps   = state.lighting_.lamps_.size();
            auto        bar     = Toolbar(state, width, send);
            const auto  trigger = bar->FindViewById(id);
            Pointer::Click(*trigger);
            Check(state.menu_ == (shape ? Menu::ADD : Menu::LIGHT), "wrong popup state");
            const auto* anchor = ToolbarTrigger(state.menu_);
            Check(anchor && Key(anchor) == id, "wrong toolbar anchor");
            const float left  = Bounds(*trigger).left();
            auto        layer = Mount(MenuLayer(state, send, width, 800, left), width);
            auto        menu  = layer->FindViewById("menu");
            Check(menu && Bounds(*menu).left() == left, "detached menu");
            Check(bool(layer->FindViewById(shape ? "primitive-menu" : "light-menu")), "wrong menu");
            std::vector<UI::Button*> rows;
            Rows(*menu, rows);
            Check(int(rows.size()) == count + int(shape), "wrong menu contents");
            if (shape && index == 0) {
                Pointer::Click(*rows.front());
                Check(
                    surface && state.objects_.size() == before, "CAD insertion crossed into mesh");
            }
            Pointer::Click(*rows[index + int(shape)]);
            Check(state.menu_ == Menu::NONE, "menu not dismissed");
            Check(state.objects_.size() == before + shape, "unexpected object count");
            Check(state.lighting_.lamps_.size() == lamps + !shape, "unexpected light count");
            if (shape) {
                Check(state.objects_.back().kind_ == index, "wrong primitive");
            } else {
                Check(state.lighting_.lamps_.back().kind_ == index, "wrong light");
            }
        }
    }
    {
        // 960 x 652 window, 2x display. The old left card covered the picked
        // top edge and its ball. Verify placement in both directions.
        auto canvas = SkRect::MakeXYWH(4, 92, 652, 532);
        const auto grips = SkRect::MakeLTRB(318.5f, 212, 346.5f, 400);
        const auto card = SkSize::Make(260, 302);
        auto moved = SurfacePanel::AvoidHandles({72, 232}, card, canvas, false, grips);
        Check(moved == SurfacePanel::Clamp({347, 232}, card, canvas), "manual card covered lower extrusion grip");
        Check(SurfacePanel::AvoidHandles(moved, card, canvas, false, grips) == moved,
              "card jumped after clearing both grips");
        for (auto size : {SkSize::Make(260, 300), SkSize::Make(260, 225)}) {
            const auto right = SurfacePanel::Place({72, 261}, size, canvas, false, SkPoint{248,315});
            Check(right.x() >= 316 && right.x() + size.width() < canvas.right(),
                  "card obscures left bevel grip");
            Check(right.y() + size.height() <= canvas.bottom() - 85.f,
                  "topology counter covered the apply button");
            const auto left = SurfacePanel::Place(right, size, canvas, false, SkPoint{515,315});
            Check(left.x()+size.width() <= 447, "card obscures right bevel grip");
            Check(SurfacePanel::Place(left, size, canvas, false, SkPoint{515,315}) == left,
                  "clear tool panel should not move");
        }
    }
    for (auto size : {SkSize::Make(260, 36), SkSize::Make(260, 292), SkSize::Make(270, 325)}) {
        const auto canvas    = SkRect::MakeXYWH(80, 92, 585, 454);
        auto       badgeSafe = SurfacePanel::Clamp({canvas.centerX() - 100, 0}, size, canvas, true);
        Check(badgeSafe.y() >= canvas.top() + 50, "panel covered workplane exit");
        auto lower = SurfacePanel::Clamp({9999, 9999}, size, canvas);
        auto upper = SurfacePanel::Clamp({-500, -500}, size, canvas);
        for (auto p :
             {SkPoint::Make(5000, -500), SkPoint::Make(5000, 175), SkPoint::Make(-500, 5000)}) {
            auto c    = SurfacePanel::Clamp(p, size, canvas);
            auto safe = SkRect::MakeXYWH(c.x(), c.y(), size.width(), size.height());
            auto axes = SkRect::MakeXYWH(
                canvas.right() - kGizmoSize - kCanvasInset,
                canvas.top() + kCanvasInset,
                kGizmoSize,
                kGizmoSize);
            Check(
                canvas.contains(safe) && !SkRect::Intersects(safe, axes),
                "floating editor overlaps camera axes");
        }
        Check(
            lower.x() + size.width() <= canvas.right() &&
                lower.y() + size.height() <= canvas.bottom() - kToolbarHeight &&
                upper.x() >= canvas.left() + 50 && upper.y() >= canvas.top(),
            "surface panel outside canvas");
    }
    {
        auto memory         = std::make_shared<SurfacePanel>();
        memory->command_    = SkPoint::Make(900, 900);
        const auto   canvas = SkRect::MakeXYWH(12, 96, 704, 490);
        const SkSize size   = SkSize::Make(1040, 800);
        for (int h : {36, 245, 312}) {
            auto tree = Mount(
                Build::Column().Width(1040).Height(800).Children(
                    Build::Column()
                        .Id("mode-overlay")
                        .Width(260)
                        .Height("auto")
                        .Attr("position", "absolute")
                        .Attr("bottom", 18)
                        .Attr("left", 44)
                        .Children(Build::Column().Height(h).Children(
                            Build::Column().Id("cad-grip").Height(36)))),
                1040);
            const auto saved = memory->command_;
            SurfacePanel::Bind(memory, *tree, size, canvas, true, [](Command, int) {});
            tree->Layout(size);
            auto       panel = tree->FindViewById("mode-overlay");
            auto       grip  = tree->FindViewById("cad-grip");
            const auto start = panel->GetBounds();
            Check(canvas.contains(start), "popup escaped on initial placement");
            auto drag =
                SurfacePanel::DragHandler(memory, *panel, *grip, canvas, true, [](Command, int) {});
            Pointer::Drag(drag, true);
            tree->Layout(size);
            Check(
                !memory->dragging_ && !memory->finder_ && start == panel->GetBounds(),
                "drag cancel lost position");
            Pointer::Drag(drag, false);
            tree->Layout(size);
            Check(
                !memory->dragging_ && memory->finder_ && memory->command_ == saved &&
                    canvas.contains(panel->GetBounds()) && panel->GetBounds() != start,
                "independent popup positions");
            memory->finder_.reset();
            const auto obstacle = SurfacePanel::Bind(memory, *tree, size, canvas, false, send);
            tree->Layout(size);
            auto bounds = tree->FindViewById("mode-overlay")->GetBounds();
            Check(obstacle == bounds.makeOffset(-canvas.left(), -canvas.top()),
                  "dimension avoidance used stale popup bounds");
            Check(
                bounds.height() == h && bounds.right() <= canvas.right() &&
                    bounds.bottom() <= canvas.bottom() - kToolbarHeight,
                "restored popup escaped after size change");
        }
    }
    ModelImport cad;
    cad.exact_ = NewSurface();
    Check(bool(cad.exact_), "missing CAD sample");
    {
        SurfaceDraft draft;
        draft.op_ = {
            SurfaceTool::ROUND, SurfaceDomain::EDGE, 0, {0, 1, 2}
        };
        draft.seeds_ = {0};
        auto matches = SurfaceMatches(*cad.exact_->surface_, draft);
        Check(
            std::ranges::find(matches, SurfaceTool::EXTRUDE) != matches.end(),
            "tangent chain hid extrusion");
        draft.seeds_.push_back(1);
        matches = SurfaceMatches(*cad.exact_->surface_, draft);
        Check(
            std::ranges::find(matches, SurfaceTool::RULED) != matches.end(),
            "tangent chain hid loft");
    }
    cad.geometry_ = cad.exact_->display_;
    model.EndImport(cad);
    model.Apply(Command::MODE, int(Mode::EDIT));
    model.Apply(Command::DESELECT_ALL, 0);
    model.Apply(Command::DESELECT_ALL, 0);
    Check(
        state.SurfaceEditing() && state.CanEdit() &&
            state.objects_[state.active_].version_ == cad.exact_,
        "a stale scene deselect detached the surface editing subject");
    {
        auto                                 display = state;
        auto&                                draft   = display.surface_;
        Command                              action{};
        int                                  item = -1;
        std::vector<std::pair<Command, int>> sent;
        auto                                 command = [&](Command c, int i) {
            sent.emplace_back(c, i);
            action = c;
            item   = i;
        };
        for (auto tool : {SurfaceTool::ROUND, SurfaceTool::SLICE}) {
            auto       failed  = display;
            auto&      preview = failed.surface_;
            const bool cutting = tool == SurfaceTool::SLICE;
            preview.engaged_ = preview.rejected_ = true;
            preview.op_                          = {
                tool, cutting ? SurfaceDomain::BODY : SurfaceDomain::EDGE, 0, {0}, 1, 55.};
            Slots controls;
            MountSurface(controls, failed, command);
            Check(bool(controls.overlay_), "rejected command stays editable");
            auto card =
                Mount(Build::Column().Width(260).Children(std::move(*controls.overlay_)), 260);
            auto apply = card->FindViewById("surface-apply");
            auto reset = card->FindViewById("cad-center-cut");
            Check(
                card->FindViewById("cad-error") && apply && !apply->IsEnabled() &&
                    bool(reset) == cutting,
                "invalid preview cannot be confirmed");
            if (reset) {
                Pointer::Click(*reset);
                Check(action == Command::SURFACE_AMOUNT && item == 0, "restore the center section");
            }
        }
        sent.clear();
        Slots slots;
        MountSurface(slots, display, command);
        auto props = Mount(std::move(slots.properties_), 264);
        for (int i : {1, 2, 3}) {
            auto choice = props->FindViewById("cad-plane-" + std::to_string(i));
            Check(bool(choice), "workplane shortcut");
            Pointer::Click(*choice);
            Check(action == Command::SURFACE_PLANE && item == i, "wrong principal plane");
        }
        auto switchCell = [&](auto& tree, const std::string& thumb, Command expected, int value) {
            auto knob = tree->FindViewById(thumb);
            Check(bool(knob), "missing CAD switch");
            auto* parent = static_cast<UI::ElementGroup*>(knob->GetParent()->GetParent());
            Pointer::Click(*parent->GetChildren().back());
            Check(action == expected && item == value, "wrong CAD switch action");
        };
        {
            auto panel = [&](SurfaceTool tool, SurfaceDomain domain, bool linked = false) {
                auto active              = display;
                active.surface_.op_      = {tool, domain, 0, {0}, 2, 5.};
                active.surface_.engaged_ = true;
                active.surface_.StartFaceExtrusion(*cad.exact_->surface_);
                if (tool == SurfaceTool::ANGLED) active.surface_.op_.secondary_ = 30.;
                if (tool == SurfaceTool::CONIC || tool == SurfaceTool::ASYMMETRIC)
                    active.surface_.op_.secondary_ = 3.;
                if (linked) {
                    active.surface_.op_.secondary_ = 3.;
                    active.surface_.ToggleSymmetry();
                }
                Slots ui;
                MountSurface(ui, active, command);
                Check(bool(ui.overlay_), "direct modeling panel");
                return Mount(Build::Column().Width(260).Children(std::move(*ui.overlay_)), 260);
            };
            auto round = panel(SurfaceTool::ROUND, SurfaceDomain::EDGE);
            auto unlock = round->FindViewById("cad-fillet-link");
            Check(bool(unlock), "distance link on round edge");
            Pointer::Click(*unlock);
            Check(action == Command::SURFACE_TOOL && item == int(SurfaceTool::CONIC),
                  "unlock conic setbacks");
            auto conic = panel(SurfaceTool::CONIC, SurfaceDomain::EDGE);
            auto asymmetric = panel(SurfaceTool::ASYMMETRIC, SurfaceDomain::EDGE);
            Check(!round->FindViewById("cad-swap-distances"), "linked distances cannot swap");
            for (auto* tree : {conic.get(), asymmetric.get()}) {
                auto swap = tree->FindViewById("cad-swap-distances");
                Check(swap && swap->IsEnabled(), "independent distances can swap");
                action = Command::SURFACE_TOOL;
                Pointer::Click(*swap);
                Check(action == Command::SURFACE_SWAP, "swap contact distances");
            }
            auto relink = conic->FindViewById("cad-fillet-link");
            auto independent = conic->FindViewById("surface-second");
            Check(relink && independent && independent->IsEnabled() &&
                      Bounds(*independent).right() <= Bounds(*relink).left(),
                  "conic second contact before the link");
            Pointer::Sample(*independent, UI::PointerEvent::Type::DOWN, 10);
            Pointer::Sample(*independent, UI::PointerEvent::Type::MOVE, 20);
            Check(action == Command::SURFACE_SECOND && item == 4000, "second contact drag");
            Pointer::Sample(*independent, UI::PointerEvent::Type::CANCEL, 0);
            // The first pixel back must move the field even after a long overshoot.
            auto scrubLimit = [&](auto field, int far, int stop, int back, Command cmd) {
                using P = UI::PointerEvent::Type;
                Pointer::Sample(*field, P::DOWN, 10);
                Pointer::Sample(*field, P::MOVE, far);
                Check(action == cmd && item == stop, "scrub stops at parameter limit");
                Pointer::Sample(*field, P::MOVE, far + (far < 10 ? 1 : -1));
                Check(action == cmd && item == back, "first pixel back from hard limit");
                Pointer::Sample(*field, P::CANCEL, 0);
            };
            scrubLimit(independent, -200, 1, 101, Command::SURFACE_SECOND);
            Pointer::Click(*relink);
            Check(action == Command::SURFACE_TOOL && item == int(SurfaceTool::ROUND),
                  "link conic setbacks");
            auto bevel = panel(SurfaceTool::CHAMFER, SurfaceDomain::EDGE);
            auto angle = bevel->FindViewById("cad-by-angle");
            Check(angle && bevel->FindViewById("cad-unlinked"), "chamfer options");
            auto paired = bevel->FindViewById("cad-linked-distance");
            Check(paired && !paired->IsEnabled(), "equal chamfer mirrors the locked setback");
            auto link = bevel->FindViewById("cad-distance-link");
            Check(link && Bounds(*paired).right() <= Bounds(*link).left(),
                  "distance link is after the two fields");
            Pointer::Click(*link);
            Check(action == Command::SURFACE_TOOL && item == int(SurfaceTool::ASYMMETRIC),
                  "unlock second chamfer setback");
            auto primary = bevel->FindViewById("surface-value");
            Check(Bounds(*primary).top() == Bounds(*paired).top() &&
                      Bounds(*primary).right() <= Bounds(*paired).left() &&
                      paired->GetBounds().width() >= 90,
                  "paired setbacks need separate readable columns");
            Pointer::Sample(*primary, UI::PointerEvent::Type::DOWN, 10);
            Pointer::Sample(*primary, UI::PointerEvent::Type::MOVE, 0);
            Check(action == Command::SURFACE_DRAG && item == 6000, "negative scrub grows bevel");
            Pointer::Sample(*primary, UI::PointerEvent::Type::CANCEL, 0);
            scrubLimit(primary, 210, 1, 101, Command::SURFACE_DRAG);
            Pointer::Click(*angle);
            Check(
                action == Command::SURFACE_TOOL && item == int(SurfaceTool::ANGLED), "angle mode");
            auto angled = panel(SurfaceTool::ANGLED, SurfaceDomain::EDGE);
            const auto first = angled->FindViewById("surface-value");
            const auto other = angled->FindViewById("cad-setback");
            const auto degrees = angled->FindViewById("surface-second");
            Check(angled->FindViewById("cad-command-title") && angled->FindViewById("cad-angle-row"),
                  "crossing updates the title and hides the degree row without detaching the panel");
            Check(first && other && degrees && other->IsEnabled() && degrees->IsEnabled() &&
                      Bounds(*first).top() == Bounds(*other).top() &&
                      Bounds(*other).bottom() <= Bounds(*degrees).top(),
                  "the editable setback shares the first row above the angle");
            Pointer::Sample(*other, UI::PointerEvent::Type::DOWN, 10);
            Pointer::Sample(*other, UI::PointerEvent::Type::MOVE, 0);
            Check(action == Command::SURFACE_SETBACK && item == 3887,
                  "derived setback scrubs in millimeters");
            Pointer::Sample(*other, UI::PointerEvent::Type::CANCEL, 0);
            scrubLimit(degrees, 301, 89999, 89499, Command::SURFACE_SECOND);
            scrubLimit(degrees, -301, 1, 501, Command::SURFACE_SECOND);
            scrubLimit(other, 201, 1, 101, Command::SURFACE_SETBACK);
            Pointer::Click(*angled->FindViewById("cad-distance-link"));
            Check(action == Command::SURFACE_TOOL && item == int(SurfaceTool::CHAMFER),
                  "linking an angle returns to equal setbacks");
            auto face = panel(SurfaceTool::EXTRUDE, SurfaceDomain::FACE);
            Check(
                face->FindViewById("surface-value") && face->FindViewById("surface-second") &&
                    face->FindViewById("cad-symmetric") && face->FindViewById("cad-extrude-mode-2"),
                "face extrusion has two distances and boolean modes");
            auto automatic = face->FindViewById("cad-extrude-auto");
            Check(automatic && face->FindViewById("cad-extrude-targets"), "automatic face target");
            Pointer::Click(*automatic);
            Check(action == Command::SURFACE_MODE && item == RegionExtrusion::kAutomatic,
                  "restore automatic boolean");
            AioModel drawingModel;
            auto drawingFile = LoadModel(FindAssets().parent_path() / "examples/surface/mounting-plate.dxf");
            Check(drawingFile.exact_ && drawingFile.geometry_->IsLine(), "load drawing without stock");
            drawingModel.EndImport(drawingFile);
            drawingModel.Apply(Command::MODE, int(Mode::EDIT));
            auto drawing = drawingModel.Get();
            Check(drawing.SurfaceEditing() && drawing.CanEdit(), "curve-only editing mode");
            const auto& sketch = *drawingFile.exact_->surface_;
            {
                auto image = rectangles ? SkSurfaces::Raster(SkImageInfo::MakeN32Premul(2200, 750)) : nullptr;
                if (image) {
                    image->getCanvas()->clear(0xff1a1b1e);
                    image->getCanvas()->scale(2, 2);
                    image->getCanvas()->translate(10, 10);
                }
                for (int mode = -1; mode < 3; ++mode) {
                    auto rect = drawing;
                    auto& draft = rect.surface_;
                    if (mode < 0) draft.pending_ = SurfaceTool::RECTANGLE;
                    else {
                        draft.rectangle_ = RectangleMode(mode);
                        draft.work_ = {PlaneSource::XY, PrincipalPlane(PlaneSource::XY, sketch.origin_)};
                        draft.BeginDrawing(SurfaceTool::RECTANGLE, *drawingFile.exact_);
                        Check(draft.rectangle_ == RectangleMode(mode), "retain rectangle on plane selection");
                    }
                    Slots slots;
                    MountSurface(slots, rect, command);
                    Check(bool(slots.overlay_), "rectangle panel");
                    auto panel = Mount(Build::Column().Width(260).Children(std::move(*slots.overlay_)), 260);
                    if (image && mode >= 0) {
                        panel->Paint(*image->getCanvas());
                        image->getCanvas()->translate(274, 0);
                    }
                    for (int i = 0; i < 3; ++i) {
                        auto button = panel->FindViewById("cad-rect-mode-" + std::to_string(i));
                        Check(button && button->IsEnabled(), "rectangle mode available");
                        Pointer::Click(*button);
                        Check(action == Command::SURFACE_RECTANGLE && item == i, "rectangle mode dispatch");
                    }
                }
                auto ready = drawing;
                auto& draft = ready.surface_;
                draft.work_ = {PlaneSource::XY, PrincipalPlane(PlaneSource::XY, sketch.origin_)};
                draft.BeginDrawing(SurfaceTool::RECTANGLE, *drawingFile.exact_);
                draft.FinishOutline({0., 0., 10., 8., 15.});
                draft.candidate_ = EditSurface(sketch, draft.op_);
                draft.running_ = false;
                Check(draft.candidate_ && draft.candidate_->surface_->curves_.size() == 10 &&
                          draft.DepthMode() == ProfileMode::SEPARATE, "rectangle on curve-only drawing");
                Slots result;
                MountSurface(result, ready, command);
                Check(bool(result.overlay_), "outline panel");
                auto panel = Mount(Build::Column().Width(260).Children(std::move(*result.overlay_)), 260);
                Check(!panel->FindViewById("cad-profile-mode-0") && !panel->FindViewById("cad-profile-mode-1") &&
                          !panel->FindViewById("surface-value") && panel->FindViewById("cad-width") &&
                          panel->FindViewById("surface-apply")->IsEnabled(), "curve-only output controls");
                if (image) panel->Paint(*image->getCanvas());
                for (int i : {2, 3}) {
                    auto option = panel->FindViewById("cad-profile-mode-" + std::to_string(i));
                    Check(option && option->IsEnabled(), "curve or solid");
                    Pointer::Click(*option);
                    Check(action == Command::SURFACE_MODE && item == i, "profile mode dispatch");
                }
                if (rectangles) {
                    Check(bool(image), "rectangle raster");
                    Nerion::Image output;
                    output.size_ = {image->width(), image->height()};
                    const auto info = image->imageInfo().makeColorType(kRGBA_8888_SkColorType);
                    output.pixels_.resize(info.computeMinByteSize());
                    Check(image->readPixels(info, output.pixels_.data(), info.minRowBytes(), 0, 0),
                          "read rectangle panels");
                    Nerion::Detail::WritePng(output, rectangles, true);
                }
            }
            auto regions = sketch.Regions();
            auto outer = std::ranges::find_if(regions, [](const auto& r) { return r.ends_.size() == 3; });
            drawing.surface_.pending_ = SurfaceTool::EXTRUDE;
            Check(outer != regions.end() &&
                      drawing.surface_.PickRegion(sketch, uint32_t(outer - regions.begin()), {}, false),
                  "select plate region");
            drawing.surface_.op_.amount_ = 6.;
            drawing.surface_.candidate_ = EditSurface(sketch, drawing.surface_.op_);
            Slots firstBody;
            MountSurface(firstBody, drawing, command);
            Check(bool(firstBody.overlay_), "first body command panel");
            auto platePanel = Mount(Build::Column().Width(260).Children(std::move(*firstBody.overlay_)), 260);
            auto accept = platePanel->FindViewById("surface-apply");
            Check(accept && accept->IsEnabled() && platePanel->FindViewById("cad-extrude-wall") &&
                      !platePanel->FindViewById("cad-extrude-mode-2") && !platePanel->FindViewById("cad-extrude-targets"),
                  "no boolean operation without a target");
            Pointer::Click(*accept);
            Check(action == Command::SURFACE_ACCEPT, "apply first plate extrusion");
            if (proof) {
                auto image = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(3320, 880));
                Check(bool(image), "offscreen command panel raster");
                auto& canvas = *image->getCanvas();
                canvas.clear(0xff1a1b1e);
                canvas.scale(2, 2);
                // Render the actual grip triangles for idle, ball hover/drag and ring hover/drag.
                for (int i = 0; i < 5; ++i) {
                    Nerion::Detail::ControlPaths paths;
                    paths.haft_ = paths.guide_ = paths.centered_ = true;
                    paths.axes_[2] = {-.8660254f, -.5f};
                    paths.pixel_ratio_ = 2;
                    paths.radius_ = 21;
                    if (i == 1) paths.highlight_ = Nerion::ControlHandle::HAFT;
                    if (i == 2) paths.active_ = Nerion::ControlHandle::HAFT;
                    auto mesh = paths.Build();
                    Check(bool(mesh), "blend grip geometry");
                    std::vector<SkPoint> points;
                    std::vector<SkColor> colors;
                    for (auto index : mesh->Indices()) {
                        auto p = mesh->Vertices()[index].position_;
                        auto c = mesh->Colors()[index];
                        points.push_back({p.x_, p.y_});
                        colors.push_back(SkColor4f{c.r_, c.g_, c.b_, c.a_}.toSkColor());
                    }
                    auto triangles = SkVertices::MakeCopy(SkVertices::kTriangles_VertexMode,
                        int(points.size()), points.data(), nullptr, colors.data());
                    canvas.save();
                    canvas.translate(54.f + 100.f * i, 302.f);
                    canvas.clipRect(SkRect::MakeLTRB(-48, -49, 48, 49));
                    canvas.drawVertices(triangles, SkBlendMode::kDst, SkPaint{});
                    PaintContactDial(canvas, {{0, 0}, i == 3, i == 4});
                    canvas.restore();
                }
                canvas.translate(14, 12);
                auto corner = display;
                corner.surface_.engaged_ = true;
                corner.surface_.op_ = {SurfaceTool::EXTRUDE, SurfaceDomain::FACE, 0, {0, 1}, 2, 8.};
                corner.surface_.extrusion_.individual_ = true;
                Slots ui;
                MountSurface(ui, corner, command);
                auto individual = Mount(Build::Column().Width(260).Children(std::move(*ui.overlay_)), 260);
                for (auto tree : {round, conic, angled, face, individual, platePanel}) {
                    tree->Paint(canvas);
                    canvas.translate(274, 0);
                }
                Nerion::Image output;
                output.size_ = {image->width(), image->height()};
                const auto info = image->imageInfo().makeColorType(kRGBA_8888_SkColorType);
                output.pixels_.resize(info.computeMinByteSize());
                Check(image->readPixels(info, output.pixels_.data(), info.minRowBytes(), 0, 0),
                      "read command panel proof");
                Nerion::Detail::WritePng(output, proof, true);
            }
            {
                SurfaceDraft extrusion;
                extrusion.op_ = {SurfaceTool::EXTRUDE, SurfaceDomain::FACE, 0, {0}, 2, 5.};
                extrusion.engaged_ = true;
                auto showExtrusion = [&] {
                    auto active = display;
                    active.surface_ = extrusion;
                    Slots ui;
                    MountSurface(ui, active, command);
                    return Mount(Build::Column().Width(260).Children(std::move(*ui.overlay_)), 260);
                };
                extrusion.op_.extrude_axis_ = glm::dvec3(.6, 0., .8);
                Check(bool(showExtrusion()->FindViewById("cad-extrude-axis")), "custom direction readout");
                for (auto [symbol, id, mode] : {
                        std::tuple{'f', "cad-extrude-free", ExtrudePick::FREE},
                        std::tuple{'v', "cad-extrude-pivot", ExtrudePick::PIVOT}}) {
                    auto key = SurfaceShortcutAction(extrusion, UI::KeyEvent{.symbol_ = uint32_t(symbol), .pressed_ = true});
                    auto button = face->FindViewById(id);
                    Check(button && key && key->first == Command::SURFACE_EXTRUDE_PICK &&
                              key->second == int(mode), "extrusion point shortcut");
                    Pointer::Click(*button);
                    Check(action == key->first && item == key->second && extrusion.BeginExtrudePick(mode) &&
                              SurfaceContext(extrusion) == Command::SURFACE_EXTRUDE_PICK,
                          "extrusion button and context cancellation");
                    auto capture = showExtrusion();
                    Check(capture->FindViewById("cad-extrude-prompt") &&
                              !capture->FindViewById("cad-extrude-axis") &&
                              !capture->FindViewById("surface-apply")->IsEnabled(),
                          "point prompt replaces axis while picking");
                }
                Check(!face->FindViewById("cad-individual"), "no multi-face option for one face");
                extrusion.BeginExtrudePick(ExtrudePick::NONE);
                extrusion.op_.extrude_axis_.reset();
                extrusion.op_.ids_ = {0, 1};
                auto multi = showExtrusion();
                Check(!multi->FindViewById("cad-extrude-auto"), "automatic mode is single-face only");
                switchCell(multi, "cad-individual", Command::SURFACE_INDIVIDUAL, 0);
                extrusion.extrusion_.individual_ = true;
                Check(!showExtrusion()->FindViewById("cad-individual-hint"), "individual enabled");
                Pointer::Click(*face->FindViewById("cad-extrude-normal"));
                Check(action == Command::SURFACE_EXTRUDE_PICK && item == int(ExtrudePick::RESET),
                      "restore normal button");
            }
            Pointer::Click(*face->FindViewById("cad-symmetric"));
            Check(action == Command::SURFACE_EXTENT, "extrude link toggles symmetry");
            auto linked       = panel(SurfaceTool::EXTRUDE, SurfaceDomain::FACE, true);
            auto reverseField = linked->FindViewById("surface-second");
            Check(
                reverseField && !reverseField->IsEnabled() &&
                    linked->FindViewById("surface-value")->IsEnabled(),
                "linked reverse field disabled");
            using Event = UI::PointerEvent::Type;
            auto wallField = face->FindViewById("cad-extrude-wall");
            Check(bool(wallField), "extrusion wall field");
            Pointer::Sample(*wallField, Event::DOWN, 10);
            Pointer::Sample(*wallField, Event::MOVE, 30);
            Check(action == Command::SURFACE_WALL_DRAG && item == 2000, "wall scrub in mm");
            Pointer::Sample(*wallField, Event::CANCEL, 0);
            Check(action == Command::SURFACE_END, "wall scrub cancelled");
            auto angleField = face->FindViewById("cad-extrude-draft");
            Check(bool(angleField), "extrusion draft field");
            Pointer::Sample(*angleField, Event::DOWN, 10);
            Pointer::Sample(*angleField, Event::MOVE, 30);
            Check(action == Command::SURFACE_DRAFT_DRAG && item == 10000, "draft scrub in degrees");
            Pointer::Sample(*angleField, Event::CANCEL, 0);
            Check(action == Command::SURFACE_END, "draft scrub cancelled");
            for (bool reverse : {false, true}) {
                auto field = std::dynamic_pointer_cast<TransformField>(
                    face->FindViewById(reverse ? "surface-second" : "surface-value"));
                Check(bool(field), "distance field");
                const int sign = reverse ? -1 : 1;
                Pointer::Sample(*field, Event::DOWN, 10);
                Pointer::Sample(*field, Event::MOVE, 10 + sign * 300);
                field->PresentScrub(sign * 7.f, sign);
                sent.clear();
                Pointer::Sample(*field, Event::MOVE, 10 + sign * 310);
                Check(sent.empty(), "continued overshoot must not restart preview");
                Pointer::Sample(*field, Event::MOVE, 10 + sign * 309);
                Check(item == 6900 &&
                      action == (reverse ? Command::SURFACE_SECOND : Command::SURFACE_DRAG),
                      "one pixel back from constrained distance");
                Pointer::Sample(*field, Event::CANCEL, 0);
                Check(action == Command::SURFACE_END, "stop released on cancellation");
            }
            sent.clear();
        }
        {
            auto        working = display;
            auto&       current = working.surface_;
            const auto& source  = *cad.exact_->surface_;
            current.BeginCut(source);
            Check(
                current.InCut() && !current.Selected() && current.Active() && !current.running_ &&
                    SurfaceContext(current) == Command::SURFACE_CANCEL,
                "C starts with an empty target slot");
            auto card = [&]() {
                Slots controls;
                MountSurface(controls, working, command);
                Check(bool(controls.overlay_), "cut panel stays mounted");
                return Mount(
                    Build::Column().Width(260).Children(std::move(*controls.overlay_)), 260);
            };
            auto click = [&](auto& tree, const char* name, Command expected, int value) {
                auto button = tree->FindViewById(name);
                Check(bool(button) && button->IsEnabled(), name);
                sent.clear();
                Pointer::Click(*button);
                Check(!sent.empty() && action == expected && item == value, name);
            };
            auto blank = card();
            Check(
                blank->FindViewById("cad-grip") &&
                    !blank->FindViewById("surface-apply")->IsEnabled() &&
                    !blank->FindViewById("cad-cut-axis-0"),
                "no accidental center cut");
            click(blank, "cad-cut-targets", Command::SURFACE_CUT_ROLE, 0);
            click(blank, "cad-cut-tools", Command::SURFACE_CUT_ROLE, 1);
            click(blank, "cad-cut-curves", Command::SURFACE_CUT_KIND, 1);
            switchCell(blank, "cad-cut-extend", Command::SURFACE_CUT_EXTEND, 0);
            switchCell(blank, "cad-cut-screen", Command::SURFACE_CUT_SCREEN, 0);
            auto hotkey = [&](unsigned symbol, Command expected, int value = 0) {
                auto key = SurfaceShortcutAction(
                    current, UI::KeyEvent{.symbol_ = symbol, .pressed_ = true});
                Check(key && key->first == expected && key->second == value, "modal cut shortcut");
            };
            hotkey('c', Command::SURFACE_CUT_KIND, 1);
            hotkey('e', Command::SURFACE_CUT_EXTEND);
            hotkey('s', Command::SURFACE_CUT_SCREEN);
            hotkey(8, Command::SURFACE_CUT_REMOVE);
            Check(
                current.PickCut(source, SurfaceDomain::BODY, 0, 0, false, false) &&
                    current.picking_tools_ && !current.running_ && current.CanCutByAxis(source),
                "body pick advances to cutters");
            Check(
                !current.PickCut(source, SurfaceDomain::FACE, 0, 0, false, false),
                "reject the target's own face");
            auto single = card();
            click(single, "cad-cut-axis-1", Command::SURFACE_AXIS, 1);
            hotkey('z', Command::SURFACE_AXIS, 2);
            current.BeginCut(source, true);
            hotkey('c', Command::SURFACE_CUT_KIND, 0);
            hotkey(9, Command::SURFACE_CUT_EXTEND);
            auto wire = card();
            Check(!wire->FindViewById("cad-cut-axis-2"), "no center plane in curve mode");
            current.CancelCut();
            Check(!current.Active() && !current.Selected(), "cancel empty C");
            sent.clear();
        }
        {
            auto nav = [&](unsigned key, bool control = false, unsigned code = 0) {
                return SurfaceNavigation(
                    draft,
                    UI::KeyEvent{
                        .code_ = code, .symbol_ = key, .pressed_ = true, .control_ = control},
                    true);
            };
            Check(!nav('1') && !nav('3', true), "selection row is independent");
            UI::KeyEvent chord{.symbol_ = '1', .pressed_ = true, .control_ = true};
            Check(SurfaceNumberChord(chord), "CAD conversion takes priority over the first tab");
            chord.symbol_ = '7';
            Check(!SurfaceNumberChord(chord), "unassigned number row selects a tab");
            chord.symbol_ = 0xffb7;
            Check(SurfaceNumberChord(chord), "keypad bottom view takes priority over tabs");
            chord.symbol_ = '=';
            Check(SurfaceMeasureKey(chord), "Ctrl+equals measures");
            {
                using C = Command;
                SurfaceDraft input;
                auto         route =
                    [&](unsigned symbol, bool shift = false, bool ctrl = false, bool alt = false) {
                        return SurfaceShortcutAction(
                            input,
                            UI::KeyEvent{
                                .symbol_  = symbol,
                                .pressed_ = true,
                                .shift_   = shift,
                                .control_ = ctrl,
                                .alt_     = alt});
                    };
                auto expect =
                    [&](unsigned symbol, bool shift, bool ctrl, bool alt, C cmd, int value = 0) {
                        auto actual = route(symbol, shift, ctrl, alt);
                        Check(
                            actual && *actual == std::pair{cmd, value}, "surface modifier routing");
                    };
                chord.shift_ = true;
                Check(!SurfaceMeasureKey(chord), "adjacent is not measure");
                chord.shift_ = false;
                auto file    = [&](unsigned symbol, bool shift) {
                    auto actual = SurfaceShortcutAction(
                        input,
                        UI::KeyEvent{
                               .symbol_ = symbol, .pressed_ = true, .shift_ = shift, .super_ = true});
                    return actual ? actual->first : C::SURFACE_CLEAR;
                };
                Check(
                    file('e', true) == C::SURFACE_EXPORT && file('o', true) == C::IMPORT_MODEL &&
                        file('o', false) == C::PROJECT_OPEN,
                    "macOS document chords in surface mode");
                SurfaceModel parts;
                parts.pieces_.resize(4);
                parts.pieces_[0].kind_ = SurfaceKind::PATCH;
                parts.pieces_[1].kind_ = SurfaceKind::SOLID;
                parts.pieces_[2].kind_ = SurfaceKind::DISK;
                parts.pieces_[3].kind_ = SurfaceKind::SOLID;
                input.hidden_          = {0, 0, 0, 1};
                Check(
                    SurfaceSelectionIds(parts, input, C::SURFACE_ALL, 1) ==
                            std::vector<uint32_t>{1} &&
                        SurfaceSelectionIds(parts, input, C::SURFACE_ALL, 2) ==
                            std::vector<uint32_t>({0, 2}),
                    "select sheets or visible solids");
                input.hidden_.clear();
                expect('=', true, true, false, C::SURFACE_ADJACENT);
                expect('+', true, true, false, C::SURFACE_ADJACENT);
                expect('!', true, false, false, C::SURFACE_TOGGLE, 1);
                expect('4', true, false, false, C::SURFACE_TOGGLE, 4);
                expect('a', false, false, true, C::SURFACE_INVERT);
                expect('h', false, false, false, C::SURFACE_HIDE, int(SurfaceHide::SELECTED));
                expect('H', true, false, false, C::SURFACE_HIDE, int(SurfaceHide::OTHERS));
                expect('h', false, false, true, C::SURFACE_HIDE, int(SurfaceHide::ALL_VISIBLE));
                expect('h', false, true, false, C::SURFACE_HIDE, int(SurfaceHide::INVERT));
                expect('r', true, false, false, C::SURFACE_REPEAT);
                expect('.', false, false, false, C::SURFACE_ISOLATE);
                expect('.', false, false, true, C::SURFACE_ISOLATE, 1);
                expect('b', false, true, false, C::SURFACE_SIDEBAR);
                expect('b', true, true, false, C::SURFACE_SIDEBAR, 1);
                expect('z', false, false, true, C::SURFACE_XRAY);
                expect('z', true, false, true, C::SURFACE_OVERLAYS);
                Check(!route('x') && !route('h', true, true), "no selection or extra modifier");
                input.op_ = {SurfaceTool::MOVE, SurfaceDomain::BODY, 1, {1}};
                expect('x', false, false, false, C::SURFACE_TOOL, int(SurfaceTool::DELETE_PIECE));
                expect(8, true, false, false, C::SURFACE_TOOL, int(SurfaceTool::DELETE_PIECE));
                input.typing_ = true;
                Check(
                    !route('x') && !route(8) && !route('.') && !route('h') && !route('1', true),
                    "numeric field owns input");
                input.typing_ = false;
                input.hidden_ = {1};
                Check(
                    ChangeVisibility(input, 3, C::SURFACE_ISOLATE, 0) && input.Hidden(0) &&
                        !input.Hidden(1) && input.Hidden(2),
                    "isolate selected piece");
                input.Clear();
                Check(
                    ChangeVisibility(input, 3, C::SURFACE_ISOLATE, 1) && input.Hidden(0) &&
                        !input.Hidden(1) && !input.Hidden(2),
                    "isolation snapshot survives deselection");
                Check(
                    ChangeVisibility(input, 3, C::SURFACE_HIDE, int(SurfaceHide::INVERT)) &&
                        !input.Hidden(0) && input.Hidden(1) && input.Hidden(2),
                    "invert hidden");
                Check(
                    ChangeVisibility(input, 3, C::SURFACE_HIDE, int(SurfaceHide::ALL_VISIBLE)) &&
                        input.hidden_.empty(),
                    "unhide all");
                input.finder_ = true;
                Check(!route('h') && !route('z', false, false, true), "finder owns keystrokes");
                auto view                        = state;
                view.surface_.view_.perspective_ = !view.perspective_;
                Check(
                    !view.RecordOrbit() && view.ViewPerspective() != view.perspective_,
                    "CAD camera changes are local");
                view.mode_ = Mode::OBJECT;
                Check(
                    view.RecordOrbit() && view.ViewPerspective() == view.perspective_,
                    "object camera behavior preserved");
            }
            chord.symbol_ = 0xffbd;
            Check(SurfaceMeasureKey(chord), "keypad equals measures");
            chord.super_ = true;
            Check(!SurfaceMeasureKey(chord), "do not consume system modifiers");
            chord.symbol_ = '2';
            Check(!SurfaceNumberChord(chord), "Command chords remain available to tabs");
            SurfaceDraft query;
            query.finder_      = true;
            query.query_       = "MEASURE";
            const auto choices = SurfaceChoices(*cad.exact_->surface_, query);
            Check(
                choices.size() == 1 && choices[0].command_ == Command::TOOL &&
                    choices[0].value_ == int(ViewportTool::MEASURE),
                "find measure distance");
            model.Apply(choices[0].command_, choices[0].value_);
            Check(state.tool_ == ViewportTool::MEASURE, "measure tool activation");
            model.Apply(Command::TOOL, int(ViewportTool::SELECT));
            query.query_      = "TOGGLE CURVES";
            const auto curves = SurfaceChoices(*cad.exact_->surface_, query);
            Check(
                curves.size() == 1 && curves[0].command_ == Command::SURFACE_VISIBILITY &&
                    curves[0].value_ == 0,
                "curve overlay command");
            query.query_     = "TOGGLE FACES";
            const auto faces = SurfaceChoices(*cad.exact_->surface_, query);
            Check(
                faces.size() == 1 && faces[0].command_ == Command::SURFACE_VISIBILITY &&
                    faces[0].value_ == 1,
                "face overlay command");
            Check(
                nav('/') == std::pair{Command::VIEW_FRAME, 0} && nav(0xffaf) == nav('/'),
                "main and keypad slash focus");
            Check(
                nav(0xffb1) == std::pair{Command::VIEW_DIRECTION, -2} &&
                    nav(0xffb1, true) == std::pair{Command::VIEW_DIRECTION, 2} &&
                    nav(0xffb3) == std::pair{Command::VIEW_DIRECTION, 1} &&
                    nav(0xffb3, true) == std::pair{Command::VIEW_DIRECTION, -1} &&
                    nav(0xffb7) == std::pair{Command::VIEW_DIRECTION, 3} &&
                    nav(0xffb7, true) == std::pair{Command::VIEW_DIRECTION, -3} &&
                    nav(0xffb5) == std::pair{Command::PROJECTION, 0},
                "six named CAD views and projection");
#if defined(__APPLE__)
            Check(
                nav('1', true, 0x53) == nav(0xffb1, true) && nav('5', false, 0x57) == nav(0xffb5) &&
                    nav('7', false, 0x59) == nav(0xffb7),
                "AppKit physical keypad");
#endif
            draft.typing_ = true;
            Check(!nav(0xffb1) && !nav(0xffb5), "numeric tool input takes precedence");
            draft.typing_ = false;
            draft.finder_ = true;
            Check(!nav('/') && !nav(0xffb3) && !nav(' '), "command search retains focus");
            draft.finder_ = false;
        }
        {
            ObjectInteraction measure;
            measure.tool_ = ViewportTool::MEASURE;
            Check(!measure.Measuring(), "disabled scene does not measure");
            measure.surface_        = draft;
            measure.surface_source_ = state.objects_[state.active_].version_;
            Check(
                measure.Measuring() && !measure.MeshHandles(),
                "surface measurement without scene transforms");
            measure.busy_ = true;
            Check(!measure.Measuring(), "replacement pauses measurement");
            measure.busy_ = false;
            measure.surface_->BeginBoolean(*measure.surface_source_->surface_);
            Check(!measure.Measuring(), "boolean picking takes precedence");
            measure.surface_.reset();
            measure.enabled_ = true;
            Check(measure.Measuring(), "existing scene measurement remains enabled");
        }
        auto balls = props->FindViewById("cad-matcaps");
        Check(
            balls && balls->GetBounds().width() > 120 && balls->GetBounds().height() > 100,
            "inspection materials fit the sidebar");
        for (int i = 0; i < kSurfaceMatcaps; ++i) {
            Pointer::Click(*balls, (i % 4 + .5f) / 4.f, (i / 4 + .5f) / 3.f);
            Check(action == Command::SURFACE_MATCAP && item == i, "swatch maps to exact material");
        }
        auto rings = InspectionMap(8, 128);
        for (std::size_t i = 0; i < rings.pixels_.size(); i += 4) {
            Check(
                rings.pixels_[i] < rings.pixels_[i + 1] &&
                    rings.pixels_[i + 1] <= rings.pixels_[i + 2],
                "ring ramp must not overflow a color channel");
        }
        auto horizontal = InspectionMap(10, 128);
        auto vertical   = InspectionMap(11, 128);
        Check(
            horizontal.pixels_.size() == 128 * 128 * 4 && horizontal.pixels_ != vertical.pixels_,
            "two zebra orientations");
        for (int i = 0; i < 128; ++i) {
            Check(
                horizontal.pixels_[4 * i] == horizontal.pixels_[0] &&
                    horizontal.pixels_[4 * i * 128] == vertical.pixels_[4 * i],
                "zebra orientation");
        }
        const auto foldId = "cad-fold-" + std::to_string(int(SurfaceSection::DISPLAY));
        auto checkTitles = [](const auto& root) {
            int checked = 0;
            for (int i = 0; i < int(SurfaceSection::COUNT); ++i) {
                auto arrow = root->FindViewById("cad-fold-" + std::to_string(i));
                if (!arrow) continue;
                auto* row = dynamic_cast<UI::ElementGroup*>(arrow->GetParent());
                Check(row && row->GetChildren().size() >= 2, "inspector heading and arrow");
                std::vector<UI::Button*> buttons;
                Rows(*row->GetChildren().front(), buttons);
                Check(buttons.empty(), "inspector title has no hover or click target");
                ++checked;
            }
            Check(checked >= 4, "inspect static headings across visible sections");
        };
        checkTitles(props);
        Pointer::Click(*props->FindViewById(foldId));
        Check(
            action == Command::SURFACE_FOLD && item == int(SurfaceSection::DISPLAY),
            "fold display");
        draft.view_.matcap_       = 10;
        draft.view_.folded_[item] = true;
        draft.view_.lens_         = CameraLens{}.WithFov(38, 1.6f, false);
        draft.Clear();
        Check(
            draft.view_.matcap_ == 10 && display.lens_ == CameraLens{} &&
                std::abs(display.ViewLens().Fov(1.6f, false) - 38) < .001f,
            "local optic survives a command");
        Slots folded;
        MountSurface(folded, display, command);
        auto panel = Mount(std::move(folded.properties_), 230);
        checkTitles(panel);
        Check(
            !panel->FindViewById("cad-matcaps") && panel->FindViewById(foldId) &&
                panel->FindViewById("camera-horizontal-fov"),
            "folding leaves lens accessible");
        {
            int        changes = 0;
            CameraLens preview;
            auto       listen = events->Subscribe<LensEdit>([&](const LensEdit& edit) {
                Check(
                    edit.before_ == display.ViewLens() && edit.after_ != edit.before_ &&
                        edit.after_.Valid(),
                    "commit a distinct viewport-local lens");
                ++changes;
            });
            auto       watch  = events->Subscribe<LensPreview>(
                [&](const LensPreview& edit) { preview = edit.lens_; });
            auto binding = BindCameraSettings(*panel, display, 1.6f, events);
            auto angle   = panel->FindViewById("camera-horizontal-fov");
            Check(
                angle->IsEnabled() && display.LensReady() && !display.ViewportReady() &&
                    !display.LightsReady(),
                "surface optics remain independent of scene editing");
            Pointer::Scrub(*angle, false, true);
            Check(preview == display.ViewLens() && changes == 0, "cancel restores exact optics");
            Pointer::Scrub(*angle, false, false);
            Check(changes == 1, "one lens change per drag");
            auto busy       = display;
            busy.importing_ = true;
            Check(!busy.LensReady(), "import excludes concurrent lens changes");
            busy              = display;
            busy.perspective_ = false;
            Check(!busy.LensReady(), "orthographic excludes perspective changes");
        }
        Pointer::Click(*panel->FindViewById("cad-lens-reset"));
        Check(action == Command::SURFACE_LENS_RESET, "reset only the local lens");
        draft.view_ = {};
        switchCell(props, "cad-curves", Command::SURFACE_VISIBILITY, 0);
        switchCell(props, "cad-faces", Command::SURFACE_VISIBILITY, 1);
        Pointer::Click(*props->FindViewById("cad-grid-up"));
        Check(action == Command::SURFACE_GRID_STEP && item == 1, "increase grid spacing");
        Pointer::Click(*props->FindViewById("cad-snap-expand"));
        Check(action == Command::SURFACE_SNAP_KIND && item == 0, "expand snap settings");
        draft.view_.snaps_open_ = true;
        Slots snapPanel;
        MountSurface(snapPanel, display, command);
        auto expanded = Mount(std::move(snapPanel.properties_), 264);
        for (int i = 0; i < 5; ++i) {
            switchCell(
                expanded, "cad-snap-kind-" + std::to_string(i), Command::SURFACE_SNAP_KIND, i + 1);
        }
        draft.view_.snaps_open_ = false;
        auto planar             = props->FindViewById("cad-planar");
        Check(planar && planar->IsEnabled(), "2D snapping toggle");
        Pointer::Click(*static_cast<UI::ElementGroup&>(*planar).GetChildren().back());
        Check(action == Command::SURFACE_PLANAR, "toggle projected snapping");
        draft.planar_ = true;
        draft.Clear();
        Check(draft.planar_ && !draft.PlanarStroke(), "2D requires active workplane");
        draft.planar_   = false;
        auto fromCamera = props->FindViewById("cad-plane-camera");
        Check(
            fromCamera && !props->FindViewById("cad-plane-selection")->IsEnabled(),
            "plane source availability");
        Pointer::Click(*fromCamera);
        Check(
            action == Command::SURFACE_PLANE && item == int(PlaneSource::CAMERA),
            "camera plane button");
        draft.work_ = {
            PlaneSource::XY, PrincipalPlane(PlaneSource::XY, cad.exact_->surface_->origin_), 1.5};
        auto badge = Mount(PlaneBadge(draft, command), 184);
        Pointer::Click(*badge->FindViewById("cad-plane-clear"));
        Check(action == Command::SURFACE_PLANE && item == 0, "plane exit");
        {
            Check(!SurfaceContext(draft), "idle context menu");
            draft.pending_ = SurfaceTool::LINE;
            Check(SurfaceContext(draft) == Command::SURFACE_CANCEL, "exit before first point");
            draft.BeginDrawing(SurfaceTool::LINE, *cad.exact_);
            Check(draft.spline_.Set(draft.op_, 0, {4, 1, 0}), "line start");
            Check(SurfaceContext(draft) == Command::SURFACE_CANCEL, "exit with only one point");
            auto second = draft;
            Check(second.spline_.Set(second.op_, 1, {5, 1, 0}), "line endpoint");
            second.RefreshStroke();
            auto ready     = second;
            ready.running_ = false;
            Check(
                SurfaceContext(second) == Command::SURFACE_ACCEPT &&
                    SurfaceContext(ready) == Command::SURFACE_ACCEPT &&
                    SurfacePreviewArrived(second, ready),
                "worker completing during right click must preserve the gesture");
            ready.finder_ = true;
            Check(
                SurfaceContext(ready) == Command::SURFACE_FIND &&
                    !SurfacePreviewArrived(second, ready),
                "right click closes search instead of applying its underlying stroke");
            ready.Clear();
            Check(!SurfacePreviewArrived(second, ready), "cancel replaces the stroke controls");
            Slots line;
            MountSurface(line, display, command);
            auto card = Mount(Build::Column().Width(260).Children(std::move(*line.overlay_)), 260);
            Check(
                card->FindViewById("cad-line-length") && card->FindViewById("cad-line-angle") &&
                    !card->FindViewById("cad-control"),
                "line dimensions");
            Pointer::Click(*card->FindViewById("cad-line-angle"));
            Check(action == Command::SURFACE_STROKE_FIELD && item == 1, "choose angle");
            draft = second;
            draft.op_.knife_ = true;
            draft.op_.plane_.reset();
            draft.op_.domain_ = SurfaceDomain::FACE;
            draft.op_.ids_ = {0};
            draft.running_ = false;
            auto knifePanel = [&] {
                Slots slots;
                MountSurface(slots, display, command);
                return Mount(Build::Column().Width(260).Children(std::move(*slots.overlay_)), 260);
            };
            auto complete = knifePanel();
            Check(!complete->FindViewById("cad-line-length"), "no third knife segment");
            draft.rejected_ = true;
            auto retry = knifePanel();
            Check(retry->FindViewById("cad-line-length") && retry->FindViewById("cad-line-angle"),
                  "retry knife with length and angle");
            draft.rejected_ = false;
            draft.knife_stage_ = KnifeStage::FIX_START;
            auto offEdge = knifePanel();
            Check(offEdge->FindViewById("cad-knife-start") &&
                      !offEdge->FindViewById("cad-line-length") &&
                      !offEdge->FindViewById("cad-line-angle"), "repair start before dimensions");
            draft.knife_stage_ = KnifeStage::CONTINUE;
            auto open = knifePanel();
            Check(!open->FindViewById("cad-knife-start") && open->FindViewById("cad-line-length"),
                  "resume dimensions after start repair");
            draft.op_.tool_ = SurfaceTool::SPLINE;
            draft.op_.spline_ = SplineMode::CONTROL;
            auto controlKnife = knifePanel();
            Check(bool(controlKnife->FindViewById("cad-knife-control")),
                  "control mode explains exterior poles");
            draft.Clear();
            draft.finder_ = true;
            draft.query_  = "LINE";
            Slots search;
            MountSurface(search, display, command);
            auto palette =
                Mount(Build::Column().Width(420).Children(std::move(*search.overlay_)), 420);
            Check(bool(palette->FindViewById("cad-command-0")), "find line row");
            Pointer::Click(*palette->FindViewById("cad-command-0"));
            Check(action == Command::SURFACE_CHOOSE && item == 0, "choose line");
            draft.Clear();
        }
        {
            draft.BeginDrawing(SurfaceTool::SPLINE, *cad.exact_);
            auto& history = draft.spline_;
            auto& path    = draft.op_.path_;
            Check(
                draft.op_.spline_ == SplineMode::THROUGH && history.Set(draft.op_, 0, {1, 1, 0}) &&
                    history.Set(draft.op_, 1, {2, 3, 0}) && history.Set(draft.op_, 2, {3, 1, 0}) &&
                    history.Set(draft.op_, 1, {2, 4, 0}),
                "spline stroke");
            Check(
                !history.Set(draft.op_, 1, {1, 1, 0}) && history.Step(draft.op_, false) &&
                    path[1] == glm::dvec2(2, 3) && history.Step(draft.op_, true) &&
                    path[1] == glm::dvec2(2, 4),
                "undo point drag");
            Check(
                history.Step(draft.op_, false) && history.Step(draft.op_, false) &&
                    path.size() == 2 && history.Set(draft.op_, 2, {4, 0, 0}) &&
                    !history.Step(draft.op_, true),
                "spline undo branch");
            draft.RefreshStroke();
            Slots panel;
            MountSurface(panel, display, command);
            auto tree = Mount(Build::Column().Width(260).Children(std::move(*panel.overlay_)), 260);
            Check(
                tree->FindViewById("cad-point-u") && tree->FindViewById("cad-point-v") &&
                    tree->FindViewById("cad-point-w") &&
                    tree->FindViewById("cad-undo-point")->IsEnabled() &&
                    !tree->FindViewById("cad-redo-point")->IsEnabled(),
                "spline fields");
            Pointer::Click(*tree->FindViewById("cad-control"));
            Check(
                action == Command::SURFACE_SPLINE_MODE && item == int(SplineMode::CONTROL),
                "control mode");
            Pointer::Click(*tree->FindViewById("cad-through"));
            Check(
                action == Command::SURFACE_SPLINE_MODE && item == int(SplineMode::THROUGH),
                "through mode");
            Pointer::Click(*tree->FindViewById("cad-undo-point"));
            Check(action == Command::SURFACE_UNPOINT && item == 0, "stroke undo");
            draft.Clear();
            draft.query_ = "SPLINE";
            Check(
                SurfaceMatches(*cad.exact_->surface_, draft) == std::vector{SurfaceTool::SPLINE},
                "find spline");
            draft.Clear();
            auto plane     = draft.work_;
            draft.work_    = {};
            draft.pending_ = SurfaceTool::SPLINE;
            Slots pending;
            MountSurface(pending, display, command);
            Check(pending.overlay_.has_value(), "spline plane picker");
            auto picker =
                Mount(Build::Column().Width(260).Children(std::move(*pending.overlay_)), 260);
            auto knife = picker->FindViewById("cad-knife");
            Check(bool(knife), "knife command before choosing a face");
            auto control = picker->FindViewById("cad-control");
            Check(
                control && picker->FindViewById("cad-through") &&
                    !picker->FindViewById("cad-point-u"),
                "choose spline mode before picking plane");
            Pointer::Click(*control);
            Check(
                action == Command::SURFACE_SPLINE_MODE && item == int(SplineMode::CONTROL) &&
                    draft.SetSplineMode(SplineMode(item)) && !draft.running_ &&
                    draft.pending_ == SurfaceTool::SPLINE &&
                    draft.op_.spline_ == SplineMode::LEGACY,
                "pending mode must not start a stroke");
            draft.work_ = plane;
            draft.BeginDrawing(SurfaceTool::SPLINE, *cad.exact_);
            Check(
                draft.op_.spline_ == SplineMode::CONTROL && history.Set(draft.op_, 0, {2, 3, 0}) &&
                    draft.SetSplineMode(SplineMode::THROUGH) && path.size() == 1 &&
                    draft.op_.spline_ == SplineMode::THROUGH && !draft.running_ &&
                    !draft.SetSplineMode(SplineMode::LEGACY),
                "carry pending mode into first point");
            draft.Clear();
        }
        {
            auto             selected = display;
            SurfaceOperation spline{SurfaceTool::SPLINE};
            spline.spline_ = SplineMode::THROUGH;
            spline.plane_  = draft.work_.OffsetFrame();
            spline.path_   = {
                {0, 0},
                {1, 2},
                {3, 0},
                {5, 4}
            };
            auto shape = EditSurface(*cad.exact_->surface_, spline);
            Check(bool(shape), "inspect spline sample");
            selected.objects_[selected.active_].version_ = shape;
            {
                auto exportState = selected;
                exportState.surface_.Clear();
                Slots controls;
                MountSurface(controls, exportState, command);
                auto panel = Mount(std::move(controls.properties_), 264);
                for (auto [id, scope] : {std::pair{"cad-export-all", SurfaceExport::STEP},
                                         std::pair{"cad-export-parts", SurfaceExport::PARTS},
                                         std::pair{"cad-export-free", SurfaceExport::FREE}}) {
                    auto button = panel->FindViewById(id);
                    Check(button && button->IsEnabled(), "mixed STEP scope enabled");
                    Pointer::Click(*button);
                    Check(action == Command::SURFACE_EXPORT && item == int(scope), "STEP scope routing");
                }
                exportState.surface_.finder_ = true;
                exportState.surface_.query_ = "EXPORT STEP";
                auto choices = SurfaceChoices(*shape->surface_, exportState.surface_);
                Check(choices.size() == 3 && std::ranges::all_of(choices, [](const auto& choice) {
                          return choice.command_ == Command::SURFACE_EXPORT;
                      }) && choices[0].value_ == int(SurfaceExport::STEP) &&
                          choices[1].value_ == int(SurfaceExport::PARTS) &&
                          choices[2].value_ == int(SurfaceExport::FREE), "STEP scope shortcut choices");
            }
            {
                auto drawing              = selected;
                drawing.surface_.pending_ = SurfaceTool::CENTER_CIRCLE;
                Slots choices;
                MountSurface(choices, drawing, command);
                Check(bool(choices.overlay_), "circle variants in the plane picker");
                auto card =
                    Mount(Build::Column().Width(260).Children(std::move(*choices.overlay_)), 260);
                for (auto tool :
                     {SurfaceTool::CENTER_CIRCLE,
                      SurfaceTool::DIAMETER_CIRCLE,
                      SurfaceTool::THREE_CIRCLE,
                      SurfaceTool::CENTER_ARC,
                      SurfaceTool::THREE_ARC,
                      SurfaceTool::TANGENT_ARC}) {
                    auto button =
                        card->FindViewById("tip-" + std::string(SurfaceLabels::titles[int(tool)]));
                    Check(button && button->IsEnabled(), "circle variant enabled with a guide");
                    Pointer::Click(*button);
                    Check(
                        action == Command::SURFACE_DRAW && item == int(tool),
                        "circle variant routing");
                }
            }
            {
                auto chain = selected;
                auto& d = chain.surface_;
                d.Clear();
                auto split = EditSurface(*shape->surface_,
                    {SurfaceTool::SPLIT_CURVE, SurfaceDomain::EDGE, 0, {0}, 2, .4});
                Check(split && split->surface_->curves_.size() == 2, "split spline for join");
                chain.objects_[chain.active_].version_ = split;
                d.SelectCurve(*split->surface_, 1, false);
                d.SelectCurve(*split->surface_, 0, true);
                d.SelectCurve(*split->surface_, 1, true);
                Check(d.curve_ && d.curve_->id_ == 0 && d.curve_group_.empty(), "toggle back to one curve");
                d.SelectCurve(*split->surface_, 1, true);
                auto cards = chains ? SkSurfaces::Raster(SkImageInfo::MakeN32Premul(1120, 720)) : nullptr;
                if (cards) {
                    cards->getCanvas()->clear(0xff1a1b1e);
                    cards->getCanvas()->scale(2, 2);
                    cards->getCanvas()->translate(10, 10);
                }
                for (bool undoJoin : {false, true}) {
                    const auto tool = undoJoin ? SurfaceTool::UNJOIN_CURVE : SurfaceTool::JOIN_CURVES;
                    auto source = chain.objects_[chain.active_].version_;
                    UI::KeyEvent key{};
                    key.symbol_ = 'j';
                    key.pressed_ = true;
                    key.alt_ = undoJoin;
                    auto shortcut = SurfaceShortcutAction(d, key);
                    Check(shortcut && shortcut->first == Command::SURFACE_TOOL &&
                              shortcut->second == int(tool), "join shortcut");
                    Slots ui;
                    MountSurface(ui, chain, command);
                    auto panel = Mount(std::move(ui.properties_), 264);
                    if (cards) {
                        panel->Paint(*cards->getCanvas());
                        cards->getCanvas()->translate(274, 0);
                    }
                    auto button = panel->FindViewById(undoJoin ? "cad-unjoin" : "cad-join");
                    Check(button && button->IsEnabled(), "chain action present");
                    Pointer::Click(*button);
                    Check(action == Command::SURFACE_TOOL && item == int(tool), "chain dispatch");
                    d.query_ = undoJoin ? "UNJOIN" : "JOIN";
                    auto choices = SurfaceChoices(*source->surface_, d);
                    Check(choices.size() == 1 && choices.front().value_ == int(tool) &&
                              choices.front().command_ == Command::SURFACE_TOOL, "chain search");
                    d.query_.clear();
                    Check(d.ChangeChain(tool) && !d.ChangeChain(tool), "one chain edit at a time");
                    auto op = d.Evaluation();
                    auto result = EditSurface(*source->surface_, op);
                    Check(bool(result), "chain edit");
                    d.SelectChainResult(*result->surface_, op, source->surface_->curves_.size());
                    chain.objects_[chain.active_].version_ = result;
                }
                Check(!d.curve_ && d.curve_group_.size() == 2 && d.Allows(SurfaceDomain::EDGE),
                      "select separated parts for rejoin");
                if (chains) {
                    Check(bool(cards), "chain raster");
                    Nerion::Image output;
                    output.size_ = {cards->width(), cards->height()};
                    const auto info = cards->imageInfo().makeColorType(kRGBA_8888_SkColorType);
                    output.pixels_.resize(info.computeMinByteSize());
                    Check(cards->readPixels(info, output.pixels_.data(), info.minRowBytes(), 0, 0),
                          "read chain panels");
                    Nerion::Detail::WritePng(output, chains, true);
                }
            }
            {
                auto fit = selected;
                auto& d = fit.surface_;
                d.Clear();
                d.SelectCurve(*shape->surface_, 0, false);
                d.query_ = "REBUILD";
                auto choices = SurfaceChoices(*shape->surface_, d);
                Check(choices.size() == 1 && choices.front().command_ == Command::SURFACE_TOOL &&
                          choices.front().value_ == int(SurfaceTool::REBUILD_CURVE), "find rebuild");
                d.query_.clear();
                d.more_ = true;
                choices = SurfaceChoices(*shape->surface_, d);
                Check(std::ranges::any_of(choices, [](auto c) {
                    return c.command_ == Command::SURFACE_TOOL && c.value_ == int(SurfaceTool::REBUILD_CURVE);
                }), "suggest rebuild");
                d.more_ = false;
                Slots sidebar;
                MountSurface(sidebar, fit, command);
                auto props = Mount(std::move(sidebar.properties_), 264);
                auto start = props->FindViewById("cad-rebuild");
                Check(start && start->IsEnabled(), "rebuild in curve properties");
                Pointer::Click(*start);
                Check(action == Command::SURFACE_TOOL && item == int(SurfaceTool::REBUILD_CURVE) &&
                          d.BeginRebuild() && SurfaceContext(d) == Command::SURFACE_ACCEPT,
                      "rebuild route and right-click confirmation");
                auto cards = rebuild ? SkSurfaces::Raster(SkImageInfo::MakeN32Premul(1660, 600)) : nullptr;
                if (cards) {
                    cards->getCanvas()->clear(0xff1a1b1e);
                    cards->getCanvas()->scale(2, 2);
                    cards->getCanvas()->translate(10, 10);
                }
                for (int i = 0; i < 3; ++i) {
                    Check(d.running_ && int(d.op_.rebuild_->method_) == i, "rebuild method");
                    if (i == 1) Check(d.UpdateRebuild(Command::SURFACE_REBUILD_COUNT, 7000), "seven controls");
                    if (i == 2) Check(d.UpdateRebuild(Command::SURFACE_REBUILD_WEIGHT, 750), "weight");
                    d.candidate_ = EditSurface(*shape->surface_, d.Evaluation());
                    d.running_ = false;
                    Check(bool(d.candidate_), "rebuild panel preview");
                    Slots ui;
                    MountSurface(ui, fit, command);
                    Check(bool(ui.overlay_), "rebuild window");
                    auto card = Mount(Build::Column().Width(260).Children(std::move(*ui.overlay_)), 260);
                    auto apply = card->FindViewById("surface-apply");
                    Check(card->FindViewById("cad-fit-error") && apply && apply->IsEnabled() &&
                          (i == 0 ? card->FindViewById("cad-fit-tolerance") && card->FindViewById("cad-fit-corners")
                           : i == 1 ? bool(card->FindViewById("cad-fit-count"))
                           : card->FindViewById("cad-fit-degree") && card->FindViewById("cad-fit-spans") &&
                             card->FindViewById("cad-fit-weight")), "rebuild mode controls");
                    if (cards) {
                        card->Paint(*cards->getCanvas());
                        cards->getCanvas()->translate(274, 0);
                    }
                    using SampleType = UI::PointerEvent::Type;
                    auto scrub = card->FindViewById(i == 0 ? "cad-fit-tolerance" : i == 1 ? "cad-fit-count" : "cad-fit-weight");
                    Pointer::Sample(*scrub, SampleType::DOWN, 10);
                    Pointer::Sample(*scrub, SampleType::MOVE, 30);
                    Check(action == (i == 0 ? Command::SURFACE_REBUILD_TOLERANCE
                                     : i == 1 ? Command::SURFACE_REBUILD_COUNT : Command::SURFACE_REBUILD_WEIGHT) &&
                              item == (i == 0 ? 30 : i == 1 ? 11000 : 950), "rebuild scrub steps");
                    Pointer::Sample(*scrub, SampleType::CANCEL, 30);
                    Check(action == Command::SURFACE_END, "rebuild scrub release");
                    if (i < 2) {
                        auto next = card->FindViewById("cad-fit-mode-" + std::to_string(i + 1));
                        Check(next && next->IsEnabled(), "switch rebuild method");
                        Pointer::Click(*next);
                        Check(action == Command::SURFACE_REBUILD_MODE && item == i+1 &&
                              d.UpdateRebuild(action, item) && !d.candidate_, "discard stale fit");
                    }
                }
                Check(d.UpdateRebuild(Command::SURFACE_REBUILD_DEGREE, 17000) && d.rejected_ &&
                          !d.running_ && !d.candidate_, "reject degree 17");
                Slots invalid;
                MountSurface(invalid, fit, command);
                auto card = Mount(Build::Column().Width(260).Children(std::move(*invalid.overlay_)), 260);
                Check(card->FindViewById("cad-error") && !card->FindViewById("surface-apply")->IsEnabled() &&
                          d.UpdateRebuild(Command::SURFACE_REBUILD_DEGREE, 3000) && d.running_ && !d.rejected_,
                      "rebuild retry");
                if (rebuild) {
                    Check(bool(cards), "rebuild raster");
                    Nerion::Image output;
                    output.size_ = {cards->width(), cards->height()};
                    const auto info = cards->imageInfo().makeColorType(kRGBA_8888_SkColorType);
                    output.pixels_.resize(info.computeMinByteSize());
                    Check(cards->readPixels(info, output.pixels_.data(), info.minRowBytes(), 0, 0),
                          "read rebuild panels");
                    Nerion::Detail::WritePng(output, rebuild, true);
                }
            }
            {
                auto offset = selected;
                auto& d = offset.surface_;
                d.Clear();
                UI::KeyEvent key{};
                key.symbol_ = 'o';
                key.pressed_ = true;
                auto shortcut = SurfaceShortcutAction(d, key);
                Check(shortcut && shortcut->first == Command::SURFACE_TOOL &&
                          shortcut->second == int(SurfaceTool::OFFSET_CURVE), "offset shortcut");
                Check(d.BeginOffset(*shape->surface_) && d.pending_ == SurfaceTool::OFFSET_CURVE,
                      "offset waits for a pick");
                d.SelectCurve(*shape->surface_, 0, false);
                d.query_ = "OFFSET CURVE";
                auto choices = SurfaceChoices(*shape->surface_, d);
                Check(choices.size() == 1 && choices.front().command_ == Command::SURFACE_TOOL &&
                          choices.front().value_ == int(SurfaceTool::OFFSET_CURVE), "find offset curve");
                d.query_.clear();
                Check(d.BeginOffset(*shape->surface_) && d.offset_guide_ && d.offset_guide_->fitted_ &&
                          !SurfaceShortcutAction(d, key), "start fitted offset");
                auto cards = offsets ? SkSurfaces::Raster(SkImageInfo::MakeN32Premul(1120, 360)) : nullptr;
                if (cards) {
                    cards->getCanvas()->clear(0xff1a1b1e);
                    cards->getCanvas()->scale(2, 2);
                    cards->getCanvas()->translate(10, 10);
                }
                for (bool reject : {false, true}) {
                    d.op_.amount_ = reject ? 20. : .05;
                    d.candidate_ = EditSurface(*shape->surface_, d.op_);
                    d.rejected_ = !d.candidate_;
                    Check(d.rejected_ == reject, "offset geometry validation");
                    Slots ui;
                    MountSurface(ui, offset, command);
                    Check(bool(ui.overlay_), "offset command window");
                    auto card = Mount(Build::Column().Width(260).Children(std::move(*ui.overlay_)), 260);
                    auto apply = card->FindViewById("surface-apply");
                    Check(card->FindViewById("surface-value") && apply && apply->IsEnabled() != reject &&
                              bool(card->FindViewById("cad-error")) == reject, "offset validation state");
                    auto flip = card->FindViewById("cad-offset-flip");
                    Check(flip && flip->IsEnabled(), "flip offset direction");
                    Pointer::Click(*flip);
                    Check(action == Command::SURFACE_AMOUNT && item == (reject ? -20000 : -50),
                          "flip offset dispatch");
                    if (cards) {
                        card->Paint(*cards->getCanvas());
                        cards->getCanvas()->translate(274, 0);
                    }
                }
                if (offsets) {
                    Check(bool(cards), "offset raster");
                    Nerion::Image output;
                    output.size_ = {cards->width(), cards->height()};
                    const auto info = cards->imageInfo().makeColorType(kRGBA_8888_SkColorType);
                    output.pixels_.resize(info.computeMinByteSize());
                    Check(cards->readPixels(info, output.pixels_.data(), info.minRowBytes(), 0, 0),
                          "read offset panels");
                    Nerion::Detail::WritePng(output, offsets, true);
                }
            }
            auto& inspect                                = selected.surface_;
            inspect.curve_                               = InspectCurve(*shape->surface_, 0);
            inspect.Filter(SurfaceDomain::POINT, false);
            Check(
                inspect.curve_ && inspect.Allows(SurfaceDomain::POINT) && !inspect.Selected() &&
                    inspect.ShortcutNumbers(),
                "independent curve selection");
            inspect.curve_point_ = 1;
            Slots point;
            MountSurface(point, selected, command);
            Check(!point.overlay_, "unexpected curve command window");
            auto panel = Mount(std::move(point.properties_), 264);
            Check(
                panel->FindViewById("cad-curve-info") && panel->FindViewById("cad-pole-index"),
                "committed curve details");
            for (const auto& [name, tool] : {std::pair{"cad-offset-curve", SurfaceTool::OFFSET_CURVE},
                                              {"cad-insert-knot", SurfaceTool::INSERT_U},
                                              {"cad-raise-degree", SurfaceTool::DEGREE_U}}) {
                auto button = panel->FindViewById(name);
                Check(button && button->IsEnabled(), "curve refinement enabled");
                Pointer::Click(*button);
                Check(action == Command::SURFACE_TOOL && item == int(tool), "curve refinement dispatch");
                inspect.query_ = tool == SurfaceTool::OFFSET_CURVE ? "OFFSET CURVE" : tool == SurfaceTool::INSERT_U ? "INSERT KNOT" : "RAISE DEGREE";
                auto hits = SurfaceChoices(*shape->surface_, inspect);
                Check(hits.size() == 1 && hits.front().value_ == int(tool), "find curve refinement");
            }
            inspect.query_.clear();
            UI::KeyEvent degreeKey{};
            degreeKey.symbol_ = 'S';
            degreeKey.shift_ = degreeKey.pressed_ = true;
            auto degree = SurfaceShortcutAction(inspect, degreeKey);
            Check(degree && degree->first == Command::SURFACE_TOOL &&
                      degree->second == int(SurfaceTool::DEGREE_U), "Shift S raises curve degree");
            inspect.pending_ = SurfaceTool::INSERT_U;
            Check(!SurfaceShortcutAction(inspect, degreeKey), "no nested elevation while placing knot");
            auto preview = knots ? SkSurfaces::Raster(SkImageInfo::MakeN32Premul(1120, 420)) : nullptr;
            if (preview) {
                preview->getCanvas()->clear(0xff1a1b1e);
                preview->getCanvas()->scale(2, 2);
                preview->getCanvas()->translate(12, 12);
            }
            for (bool invalid : {false, true}) {
                inspect.knot_percent_ = invalid ? 100. : 37.5;
                inspect.rejected_ = invalid;
                Slots knot;
                MountSurface(knot, selected, command);
                Check(knot.overlay_.has_value(), "insert knot panel");
                auto panel = Mount(Build::Column().Width(260).Children(std::move(*knot.overlay_)), 260);
                auto apply = panel->FindViewById("cad-knot-apply");
                Check(panel->FindViewById("cad-knot-position") && apply && apply->IsEnabled() != invalid,
                      "knot position and validation");
                if (preview) {
                    panel->Paint(*preview->getCanvas());
                    preview->getCanvas()->translate(274, 0);
                }
            }
            if (knots) {
                Check(bool(preview), "knot raster");
                Nerion::Image output;
                output.size_ = {preview->width(), preview->height()};
                const auto info = preview->imageInfo().makeColorType(kRGBA_8888_SkColorType);
                output.pixels_.resize(info.computeMinByteSize());
                Check(preview->readPixels(info, output.pixels_.data(), info.minRowBytes(), 0, 0),
                      "read knot panels");
                Nerion::Detail::WritePng(output, knots, true);
            }
            inspect.pending_.reset();
            inspect.rejected_ = false;
            auto reverse = panel->FindViewById("cad-reverse-curve");
            Check(reverse && reverse->IsEnabled(), "reverse curve cell");
            Pointer::Click(*reverse);
            Check(action == Command::SURFACE_TOOL && item == int(SurfaceTool::REVERSE),
                  "reverse curve dispatch");
            inspect.query_ = "REVERSE";
            auto choices = SurfaceChoices(*shape->surface_, inspect);
            Check(choices.size() == 1 && choices[0].command_ == Command::SURFACE_TOOL &&
                      choices[0].value_ == int(SurfaceTool::REVERSE), "find reverse for curve");
            inspect.BeginBridge();
            Check(
                !inspect.curve_ && !inspect.curve_point_ && !inspect.curve_change_,
                "stale poles after command switch");
        }
        draft.BeginBridge();
        Check(
            draft.pending_ && !draft.running_ && draft.op_.bridge_ && draft.op_.bridge_->trim_ &&
                draft.op_.bridge_->ends_[0].order_ == 2 && draft.op_.bridge_->ends_[1].order_ == 2,
            "bridge defaults");
        for (int stage = 0; stage <= 2; ++stage) {
            if (stage == 1) {
                Check(
                    draft.PickBridge(0, .85) && !draft.PickBridge(0, .15) && draft.pending_ &&
                        !draft.running_ && draft.bridge_slot_ == 1,
                    "bridge first pick");
            }
            if (stage == 2) {
                Check(
                    draft.PickBridge(1, .2) && !draft.pending_ && draft.running_ &&
                        !draft.op_.bridge_->ends_[1].forward_,
                    "bridge second pick");
            }
            Slots panel;
            MountSurface(panel, display, command);
            Check(bool(panel.overlay_) && !panel.footer_, "bridge popup");
            auto popup =
                Mount(Build::Column().Width(260).Children(std::move(*panel.overlay_)), 260);
            auto card  = popup->FindViewById("cad-command");
            auto apply = popup->FindViewById("surface-apply");
            Check(
                card && card->GetBounds().height() < 420 && apply &&
                    apply->IsEnabled() == (stage == 2) && popup->FindViewById("cad-param-a") &&
                    popup->FindViewById("cad-tension-b") && popup->FindViewById("cad-trim") &&
                    popup->FindViewById("cad-comb"),
                "bridge popup controls");
            if (stage == 2) {
                for (bool fine : {false, true}) {
                    sent.clear();
                    Pointer::Scrub(*popup->FindViewById("cad-param-b"), fine, true);
                    Check(
                        sent.size() == 4 && sent.front().first == Command::SURFACE_DRAG &&
                            sent[1] == std::pair{Command::SURFACE_BRIDGE_B, fine ? 210 : 300} &&
                            sent[2] == std::pair{Command::SURFACE_BRIDGE_B, 200} &&
                            sent.back().first == Command::SURFACE_END,
                        "parameter scrub rollback");
                }
                sent.clear();
                Pointer::Scrub(*popup->FindViewById("cad-tension-a"), false, false);
                Check(
                    sent.size() == 4 && sent[2] == std::pair{Command::SURFACE_TENSION_A, 1200} &&
                        sent.back().first == Command::SURFACE_END,
                    "tension scrub commit");
            }
            for (int end = 0; end < 2; ++end) {
                auto sense = popup->FindViewById(end ? "cad-sense-B" : "cad-sense-A");
                Check(bool(sense), "sense button");
                Pointer::Click(*sense);
                Check(action == Command::SURFACE_SENSE && item == end, "sense dispatch");
                for (int g = 0; g < 4; ++g) {
                    auto button = popup->FindViewById(
                        "cad-order-" + std::to_string(end) + "-" + std::to_string(g));
                    Check(bool(button), "continuity button");
                    Pointer::Click(*button);
                    Check(
                        action == Command::SURFACE_CONTINUITY && item == 4 * end + g,
                        "continuity dispatch");
                }
            }
        }
        draft.pending_     = SurfaceTool::BRIDGE;
        draft.bridge_slot_ = 0;
        draft.UpdateBridge();
        Check(
            !draft.running_ && draft.PickBridge(2, .35) &&
                draft.op_.ids_ == std::vector<uint32_t>{2, 1} && draft.running_ &&
                draft.work_.Locked(),
            "replace bridge start");
        {
            auto next    = state;
            auto version = EditSurface(
                *cad.exact_->surface_, {SurfaceTool::ROUND, SurfaceDomain::EDGE, 0, {0}, 2, 1.});
            Check(bool(version), "history sample edit");
            next.objects_[next.active_].version_ = version;
            const DocumentItem change(state, next, {});
            next.surface_       = draft;
            next.surface_.grid_ = true;
            auto undone         = change.Restore(next, false);
            Check(
                undone.surface_.work_ == draft.work_ && undone.surface_.grid_ &&
                    !undone.surface_.Active() && !undone.surface_.running_,
                "undo lost live plane or restored preview");
            undone.surface_.grid_ = false;
            auto redone           = change.Restore(undone, true);
            Check(
                redone.surface_.work_ == draft.work_ && !redone.surface_.grid_,
                "redo restored stale preferences");
            next.objects_[next.active_].version_ = NewSurface();
            Check(
                !change.Restore(next, false).surface_.work_.Locked(),
                "plane leaked across sources");
        }
        draft.Clear();
        Check(
            !draft.pending_ && !draft.op_.bridge_ && !draft.comb_ && draft.work_.Locked(),
            "cancel bridge");
        {
            auto  scene     = display;
            auto& ext       = scene.surface_;
            ext.view_.rail_ = false;
            ext.op_         = {
                SurfaceTool::EXTRUDE, SurfaceDomain::AUTO, 0, {0, 1}
            };
            ext.op_.source_ = ExtrudeSource::PROFILE;
            ext.engaged_    = true;
            ext.extrusion_  = {ExtrudeMode::CUT, {0}, false};
            Slots profile;
            profile.tools_ = Build::Column();
            MountSurface(profile, scene, command);
            Check(
                !profile.tools_ && profile.overlay_.has_value(),
                "hidden CAD rail must also suppress the object toolbar");
            auto popup =
                Mount(Build::Column().Width(260).Children(std::move(*profile.overlay_)), 260);
            auto card   = popup->FindViewById("cad-command");
            auto target = popup->FindViewById("cad-extrude-targets");
            Check(
                card && card->GetBounds().height() <= 390 && target &&
                    target->GetBounds().width() >= 200 && popup->FindViewById("cad-extrude-count"),
                "region extrusion fits the command card");
            Pointer::Click(*target);
            Check(action == Command::SURFACE_BOOL_ROLE, "reselect target bodies");
            for (int i = 0; i < 5; ++i) {
                auto option = popup->FindViewById("cad-extrude-mode-" + std::to_string(i));
                Check(bool(option), "extrusion mode missing");
                Pointer::Click(*option);
                Check(
                    action == Command::SURFACE_MODE && item == i,
                    "wrong region extrusion operation");
            }
        }
        for (auto t : {SurfaceTool::CIRCLE, SurfaceTool::RECTANGLE, SurfaceTool::HEXAGON}) {
            draft.BeginDrawing(t, *cad.exact_);
            draft.op_.profile_ = SurfaceProfile{0, 0, 5, 5, 0, ProfileMode::SEPARATE};
            Slots profile;
            MountSurface(profile, display, command);
            Check(profile.overlay_.has_value() && !profile.footer_, "dimensions left popup");
            auto popup =
                Mount(Build::Column().Width(260).Children(std::move(*profile.overlay_)), 260);
            auto card   = popup->FindViewById("cad-command");
            auto redraw = popup->FindViewById("cad-redraw");
            Check(
                card && card->GetBounds().height() <= 390 && redraw &&
                    popup->FindViewById("cad-width") && popup->FindViewById("surface-apply"),
                "profile popup lost controls or overflowed");
            for (int mode = 0; mode < 4; ++mode) {
                auto option = popup->FindViewById("cad-profile-mode-" + std::to_string(mode));
                Check(option && option->IsEnabled(), "solid has all profile modes");
                Pointer::Click(*option);
                Check(action == Command::SURFACE_MODE && item == mode, "profile output dispatch");
            }
            Pointer::Click(*redraw);
            Check(action == Command::SURFACE_REDRAW, "redraw action");
        }
    }
    for (float width : {960.f, 1110.f, 1600.f}) {
        for (auto domain :
             {SurfaceDomain::AUTO,
              SurfaceDomain::BODY,
              SurfaceDomain::FACE,
              SurfaceDomain::EDGE,
              SurfaceDomain::POINT}) {
            auto display        = state;
            display.edit_width_ = ToolbarWidth(width);
            if (domain != SurfaceDomain::AUTO) {
                display.surface_.op_.domain_ = domain;
                display.surface_.op_.ids_    = {0};
            }
            for (bool finding : {false, true}) {
                display.surface_.finder_ = finding;
                Slots slots;
                MountSurface(slots, display, send);
                auto layout = Mount(
                    Build::Column().Children(
                        TitleBar(display, send, std::move(slots.header_), width),
                        std::move(slots.properties_)),
                    width);
                Check(bool(layout->FindViewById("tip-@cadCommands")), "missing command finder");
                Check(
                    bool(layout->FindViewById("cad-normal")) ==
                        (domain == SurfaceDomain::FACE && !finding),
                    "normal view control");
            }
        }
    }
    for (float width : {960.f, 1110.f, 1600.f}) {
        for (auto tool :
             {SurfaceTool::ROUND,
              SurfaceTool::PUSH,
              SurfaceTool::MOVE,
              SurfaceTool::LINE,
              SurfaceTool::LINEAR_ARRAY,
              SurfaceTool::ANGLED}) {
            auto display        = state;
            display.edit_width_ = ToolbarWidth(width);
            auto& draft         = display.surface_;
            draft.engaged_      = true;
            draft.op_           = {
                tool,
                tool == SurfaceTool::MOVE || tool == SurfaceTool::LINEAR_ARRAY ? SurfaceDomain::BODY
                          : tool == SurfaceTool::PUSH || tool == SurfaceTool::LINE ? SurfaceDomain::FACE
                                                                                   : SurfaceDomain::EDGE,
                0,
                {0}};
            Slots slots;
            MountSurface(slots, display, send);
            Check(bool(slots.overlay_) && !slots.footer_, "floating parameters");
            auto layout = Mount(
                Build::Column().Children(
                    TitleBar(display, send, std::move(slots.header_), width),
                    std::move(*slots.tools_),
                    std::move(*slots.navigation_),
                    std::move(*slots.overlay_),
                    std::move(slots.properties_)),
                width);
            Check(
                layout->FindViewById("cad-command") && layout->FindViewById("cad-grip") &&
                    layout->FindViewById("surface-apply") &&
                    layout->FindViewById("tip-rail-@cadLine") &&
                    layout->FindViewById("cad-dock-@boolean") && layout->FindViewById("cad-more"),
                "surface controls missing");
        }
        for (auto tool : {SurfaceTool::RECTANGLE, SurfaceTool::CIRCLE, SurfaceTool::HEXAGON}) {
            auto display        = state;
            display.edit_width_ = ToolbarWidth(width);
            auto& draft         = display.surface_;
            draft.op_           = {tool, SurfaceDomain::FACE, 0, {0}};
            for (int step = 0; step < 3; ++step) {
                if (step == 1) {
                    draft.op_.profile_ = SurfaceProfile{0, 0, 5, 5};
                }
                if (step == 2) {
                    draft.op_.profile_->mode_ = ProfileMode::THROUGH;
                }
                Check(draft.Drawing() == (step == 0) && draft.Active(), "unfinished sketch state");
                Slots slots;
                MountSurface(slots, display, send);
                auto layout = Mount(
                    Build::Column().Children(
                        TitleBar(display, send, std::move(slots.header_), width),
                        std::move(slots.properties_),
                        std::move(*slots.footer_)),
                    width);
                Check(bool(layout->FindViewById("surface-apply")), "sketch controls");
                Check(
                    bool(layout->FindViewById("surface-live")) ==
                        (step == 1 && display.edit_width_ >= 460),
                    "depth readout");
            }
        }
    }
    {
        auto display = state;
        auto array   = EditSurface(
            *cad.exact_->surface_,
            {SurfaceTool::LINEAR_ARRAY, SurfaceDomain::BODY, 0, {0}, 0, 50., 7.});
        Check(bool(array), "assembly seed");
        display.objects_[display.active_].version_ = array;
        display.surface_.op_   = {SurfaceTool::MOVE, SurfaceDomain::BODY, 0, {0}};
        display.surface_.page_ = 1;
        Command action{};
        int     item  = 0;
        auto    panel = [&] {
            Slots slots;
            MountSurface(slots, display, [&](Command cmd, int id) {
                action = cmd;
                item   = id;
            });
            return Mount(std::move(slots.properties_), 252);
        };
        auto props = panel();
        auto add   = props->FindViewById("cad-operand-6");
        Check(add && !props->FindViewById("cad-part-0"), "part paging");
        Pointer::Click(*add);
        Check(action == Command::SURFACE_PLUS && item == 6, "assembly second operand");
        display.surface_.op_ = {
            SurfaceTool::CUT, SurfaceDomain::BODY, 0, {0, 6},
               2, 1.
        };
        auto boolean = panel();
        auto swap    = boolean->FindViewById("cad-swap");
        Check(bool(swap), "swap operands");
        Pointer::Click(*swap);
        Check(action == Command::SURFACE_SWAP, "swap action");
        auto& draft = display.surface_;
        for (int n = 0; n <= 3; ++n) {
            draft.Clear();
            draft.op_.domain_ = SurfaceDomain::BODY;
            for (int i = 0; i < n; ++i) {
                draft.op_.ids_.push_back(i);
            }
            draft.BeginBoolean(*array->surface_);
            Slots mode;
            MountSurface(mode, display, [&](Command c, int value) {
                action = c;
                item   = value;
            });
            Check(bool(mode.overlay_) && draft.running_ == (n >= 2), "Boolean preselection");
            auto card = Mount(Build::Column().Width(260).Children(std::move(*mode.overlay_)), 260);
            for (int i = 0; i < 4; ++i) {
                auto button = card->FindViewById("cad-bool-" + std::to_string(i));
                Check(bool(button), "missing boolean mode");
                Pointer::Click(*button);
                Check(action == Command::SURFACE_BOOL_MODE && item == i, "Boolean mode routing");
            }
            if (n >= 2) {
                auto dock = Mount(std::move(*mode.navigation_), 450);
                for (auto kind : {SurfaceTool::MOVE, SurfaceTool::ROTATE, SurfaceTool::SCALE}) {
                    const auto name  = SurfaceLabels::titles[int(kind)];
                    auto       entry = dock->FindViewById("cad-dock-" + std::string(name));
                    Check(bool(entry), "tool transform in boolean dock");
                    Pointer::Click(*entry);
                    Check(
                        action == Command::SURFACE_BOOL_MOTION && item == int(kind),
                        "tool transform routed");
                }
                Pointer::Click(*card->FindViewById("cad-bool-swap"));
                Check(action == Command::SURFACE_SWAP, "swap both roles in the dialog");
            }
            Pointer::Click(*card->FindViewById("cad-bool-targets"));
            Check(action == Command::SURFACE_BOOL_ROLE && item == 0, "pick targets");
            Pointer::Click(*card->FindViewById("cad-bool-tools"));
            Check(action == Command::SURFACE_BOOL_ROLE && item == 1, "pick tools");
        }
    }
    model.Apply(Command::MODE, int(Mode::RENDER));
    auto       render = Mount(RenderHeader(state, send, 1600), 1600);
    const auto lights = render->FindViewById("add-light");
    Check(bool(lights), "missing renderer light control");
    Pointer::Click(*lights);
    Check(state.menu_ == Menu::LIGHT, "render toolbar light menu");
}

}
}

/**
 * @brief Check every shipped locale at both sides of the compact title bar transition.
 * @return Nonzero on a routing, localization or layout regression.
 */
int main(int argc, char** argv) {
    using namespace XOS::Sr3d::Detail;
    try {
        XOS::Common::RunLoop loop(32);
        auto                 events = std::make_shared<WindowEvents>(loop.GetTaskRunner());
        const auto           send   = ActionPublisher(events);
        for (int domain : {0, 1, 2}) {
            ObjectInteraction shown;
            shown.edit_ = shown.show_cage_ = true;
            shown.domain_ = domain;
            shown.parts_ = {1, 2};
            auto next = shown;
            next.handle_tool_ = domain == 2 ? MeshHandle::INSET : MeshHandle::BEVEL;
            next.busy_ = true;
            Check(next.SameEditOverlay(shown), "Tool or busy state rebuilt the edit overlay");
            next.pick_through_ = true;
            Check(!next.SameEditOverlay(shown), "Depth policy retained stale overlay");
            next = shown;
            next.parts_.pop_back();
            Check(!next.SameEditOverlay(shown), "Selection retained stale overlay");
            next = shown;
            next.domain_ = (domain + 1) % 3;
            Check(!next.SameEditOverlay(shown), "Domain retained stale overlay");
        }
        for (const auto& language : kLanguages) {
            Check(SetLanguage(language.locale_), language.locale_);
            CheckOrbitCapture(events, send);
            for (float width : {960.f, 1139.f, 1140.f, 1280.f, 1600.f}) {
                CheckEditAnchors(width, send);
                State state;
                (void)Toolbar(state, width, send);
                state.lighting_.lamps_.emplace_back();
                state.importing_ = true;
                (void)Toolbar(state, width, send);
            }
        }
        const bool proof = argc == 3 && std::string_view(argv[1]) == "--surface-panels";
        const bool rectangles = argc == 3 && std::string_view(argv[1]) == "--rectangle-panels";
        const bool knots = argc == 3 && std::string_view(argv[1]) == "--knot-panels";
        const bool chains = argc == 3 && std::string_view(argv[1]) == "--chain-panels";
        const bool offsets = argc == 3 && std::string_view(argv[1]) == "--offset-panels";
        const bool rebuild = argc == 3 && std::string_view(argv[1]) == "--rebuild-panels";
        if (proof || rectangles || knots || chains || offsets || rebuild) Check(SetLanguage("zh"), "zh");
        CheckRoutes(events, proof ? argv[2] : nullptr, rectangles ? argv[2] : nullptr, knots ? argv[2] : nullptr,
                    chains ? argv[2] : nullptr, offsets ? argv[2] : nullptr, rebuild ? argv[2] : nullptr);
        std::cout << "Sr3D toolbar and menu checks passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
