/**
 * @file orbit-tests.cc
 * @brief Exercise window isolation, gesture history and worker delivery without a GPU.
 */

#include "app/sr3d/model/theme.h"
#include "app/sr3d/components/module/surface/contact-dial.h"
#include "app/sr3d/components/act/aio/m.h"
#include "app/sr3d/components/act/aio/selection-key.h"
#include "app/sr3d/components/act/host/form-token.h"
#include "app/sr3d/components/act/printer/m.h"
#include "app/sr3d/components/module/render-properties/m.h"
#include "app/sr3d/components/module/tabs/layout.h"
#include "app/sr3d/historical/history.h"
#include "app/sr3d/historical/items/document.h"
#include <memory>
#include "app/sr3d/components/res/languages.h"
#include "app/sr3d/components/module/transform-field/m.h"
#include "app/sr3d/components/module/base/sculpt-bar.h"
#include "app/sr3d/components/module/brush-adjust/m.h"
#include "app/sr3d/components/module/brush-rail/m.h"
#include "app/sr3d/components/module/tool-rail/m.h"
#include "app/sr3d/components/module/dashboard/ruler.h"
#include "app/sr3d/components/module/dashboard/placement.h"
#include "app/sr3d/components/module/dashboard/pose-reset.h"
#include "app/sr3d/components/module/dashboard/proportional-scale.h"
#include "app/sr3d/components/act/host/output-name.h"
#include "app/sr3d/components/act/export/m.h"
#include "app/sr3d/event/action.h"
#include "app/sr3d/model/panorama.h"
#include "app/sr3d/event/basis.h"
#include "app/sr3d/components/module/dashboard-view-wheel/m.h"
#include "app/sr3d/components/module/gizmo/projection.h"
#include "app/sr3d/components/module/dashboard/spherical-camera.h"
#include "app/sr3d/components/module/dashboard/orbit-motion.h"
#include "app/sr3d/components/module/dashboard/edit-scroll.h"
#include "app/sr3d/components/module/dashboard/view-fit.h"
#include "app/sr3d/components/module/dashboard/inspection-frame.h"
#include "app/sr3d/components/module/dashboard/m.h"
#include "app/sr3d/components/module/dashboard/handle-motion.h"
#include "app/sr3d/components/module/dashboard/frame-motion.h"
#include "app/sr3d/components/module/orbit/zoom-scale.h"
#include "common/thread/run-loop.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <functional>
#include <iostream>
#include <limits>
#include <numbers>
#include <stdexcept>
#include <thread>

namespace {

using namespace XOS::Sr3d::Detail;

/**
 * @brief Keep the checks active in release builds.
 * @param condition Required invariant.
 * @param message Diagnostic on failure.
 */
void Require(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/**
 * @brief Check default policy, both native appearances and menu-only transitions.
 */
void TestAppearance() {
    static_assert(ParseTheme("") == ThemeMode::DARK);
    static_assert(ParseTheme("unknown") == ThemeMode::DARK);
    static_assert(ParseTheme("dark") == ThemeMode::DARK);
    static_assert(ParseTheme("light") == ThemeMode::LIGHT);
    static_assert(ParseTheme("system") == ThemeMode::SYSTEM);
    for (const bool dark : {false, true}) {
        Require(UseLightTheme(ThemeMode::LIGHT, dark), "Light mode followed desktop");
        Require(!UseLightTheme(ThemeMode::DARK, dark), "Dark mode followed desktop");
        Require(UseLightTheme(ThemeMode::SYSTEM, dark) != dark, "System appearance ignored");
    }

    /*
     * An appearance choice is not a geometry operation and cannot dirty a document.
     */
    AioModel model;
    auto     state = model.Get();
    state.repair_workspace_ = true;
    state.import_failed_    = true;
    state.mesh_error_       = true;
    model.Restore(state);
    model.Apply(Command::THEME_MENU, 0);
    Require(model.Get().menu_ == Menu::THEME, "No appearance menu during repair");
    model.Apply(Command::THEME, int(ThemeMode::LIGHT));
    const auto& next = model.Get();
    Require(next.menu_ == Menu::NONE && next.repair_workspace_ && next.import_failed_ &&
                next.mesh_error_ && next.objects_ == state.objects_ &&
                next.project_dirty_ == state.project_dirty_,
            "Appearance change modified the document");
    model.Apply(Command::THEME_MENU, 0);
    model.Apply(Command::DISMISS, 0);
    Require(model.Get().menu_ == Menu::NONE && model.Get().mesh_error_,
            "Menu dismissal cleared a document error");
}

/**
 * @brief Match the original framing and verify that both editable field angles drive one lens.
 */
void TestCameraLens() {
    const CameraLens automatic;
    const CameraLens normal{36, 50};
    const CameraLens tele{36, 100};
    Require(
        automatic.Valid() && !CameraLens{20, 0}.Valid() &&
            !CameraLens{36, std::numeric_limits<float>::infinity()}.Valid(),
        "Invalid physical optics accepted");
    Require(
        std::abs(normal.Fov(1.5f, false) - 39.59775f) < .0001f &&
            std::abs(normal.Fov(1.5f, true) - 26.99147f) < .0001f,
        "Full frame 50 mm FOV");

    /*
     * The auto lens keeps the old fit even on a portrait canvas. A physical lens instead
     * keeps horizontal coverage stable as the window or output aspect changes.
     */
    for (const float aspect : {.6f, 1.f, 1.5f, 16.f / 9.f, 2.4f}) {
        for (const auto& lens : {automatic, normal, tele}) {
            const auto targetHeight = lens.FrameSpan(aspect) / std::min(aspect, 1.f);
            for (int i = 1; i <= 100; ++i) {
                const float weight = .01f * i;
                const float fov = ProjectionFov(lens.Fov(aspect, true), weight);
                const double span = 2. * kEyeDistance / weight *
                                    std::tan(fov * std::numbers::pi / 360.);
                Require(std::abs(span / targetHeight - 1.) < 1.e-6,
                        "Changing projection altered the pivot-plane scale");
            }
        }
        const float height = kFrameSpan / std::min(aspect, 1.f);
        const float legacy =
            360.f * std::atan(height / (2.f * kEyeDistance)) / std::numbers::pi_v<float>;
        Require(
            automatic.FrameSpan(aspect) == kFrameSpan &&
                std::abs(automatic.Fov(aspect, true) - legacy) < .0001f,
            "Default camera changed on resize");
        Require(
            normal.Fov(aspect, false) == normal.Fov(1, false),
            "Physical lens changed horizontal coverage");
        for (const auto field : {LensField::HORIZONTAL, LensField::VERTICAL}) {
            const auto edit = normal.Edit(field, tele.Read(field, aspect), aspect);
            Require(
                std::abs(edit.focal_mm_ - tele.focal_mm_) < .0001f &&
                    edit.sensor_mm_ == normal.sensor_mm_,
                "Field angle did not recover its focal length");
        }
        const auto sensor = automatic.Edit(LensField::SENSOR, 24.f, aspect);
        Require(
            sensor.focal_mm_ == automatic.FocalLength(aspect) &&
                sensor.Fov(aspect, false) < automatic.Fov(aspect, false),
            "Sensor edit changed focal length");
    }
    Require(
        normal.Edit(LensField::FOCAL, -100.f, 1) == normal &&
            normal.Edit(LensField::VERTICAL, 180.f, 1) == normal &&
            normal.Edit(LensField::SENSOR, std::numeric_limits<float>::quiet_NaN(), 1) == normal,
        "Invalid input changed physical optics");

    /*
     * A doubled focal length halves the target-plane scale and doubles the dolly distance
     * required to frame a flat object. Orthographic navigation retains the original scale.
     */
    DashboardDisplay display;
    display.lens_        = normal;
    const float span     = display.FrameSpan(1.5f);
    display.lens_        = tele;
    const float zoom     = display.FrameSpan(1.5f);
    display.perspective_ = false;
    Require(span == zoom * 2 && display.FrameSpan(1.5f) == kFrameSpan, "Projection lens leak");
    const auto anchor = ZoomAnchor(600, 200, 900, 600, 1, span);
    const auto tight  = ZoomAnchor(600, 200, 900, 600, 1, zoom);
    Require(anchor[0] == tight[0] * 2 && anchor[1] == tight[1] * 2, "Cursor zoom lens scale");
    const std::array<std::array<float, 3>, 2> flat{
        {{-75, -75, 0}, {75, 75, 0}}
    };
    const auto a = FittedPose({0, 0}, flat, 900, 600, 1, true, span);
    const auto b = FittedPose({0, 0}, flat, 900, 600, 1, true, zoom);
    Require(std::abs(b.radius_ - 2 * a.radius_) < .0001f, "Frame selection ignored optics");

    AioModel model;
    model.Apply(Command::MODE, int(Mode::RENDER));
    model.Apply(Command::TRACE, 0);
    model.Apply(Command::CAMERA, 0);
    const auto before = model.Get();
    Require(before.tab_ == 3 && before.tier_ == RenderTier::TRACE, "Camera changed render tier");
    model.Apply(Command::LENS_PRESET, 50);
    const auto         after = model.Get();
    const DocumentItem change(before, after, {});
    Require(
        after.lens_ == normal && change.Restore(after, false).lens_ == automatic &&
            change.Restore(before, true).lens_ == normal,
        "Lens undo or redo lost optics");
    model.Apply(Command::PROJECTION, 0);
    model.Apply(Command::LENS_PRESET, 85);
    Require(
        model.Get().SavedCamera() == ProjectCamera{normal, false},
        "Orthographic lens edit was accepted");
    model.Apply(Command::PROJECTION, 1);
    model.Apply(Command::LENS_RESET, 0);
    Require(model.Get().SavedCamera() == ProjectCamera{}, "Reset did not resume automatic fit");
}

/**
 * @brief Verify exact framing endpoints and continuous view motion across a long pan.
 */
void TestFrameMotion() {
    OrbitPose start;
    start.radius_ = .4f;
    auto end      = start;
    end.radius_   = .12f;
    end.target_   = {900, -100, 200};
    const FrameMotion motion(start, end, 1);
    Require(motion.At(0) == start && motion.At(motion.Duration()) == end, "frame endpoints");
    float previous = 0;
    for (int frame = 1; frame <= 240; ++frame) {
        const auto pose = motion.At(motion.Duration() * frame / 240);
        Require(
            pose.target_[0] >= previous && pose.target_[0] <= end.target_[0] &&
                pose.radius_ >= end.radius_ && pose.radius_ <= OrbitPose::kMaxRadius,
            "frame animation overshot");
        previous = pose.target_[0];
    }
    const FrameMotion still(start, start, 1);
    Require(still.At(.01) == start, "stationary frame moved");
}

/** @brief Switching render inspectors must not take a user away from the UV controls. */
void TestRenderInspector() {
    AioModel editor;
    auto     initial = editor.Get();
    initial.objects_.resize(2);
    initial.active_           = 0;
    initial.selected_objects_ = {0};
    editor.Restore(std::move(initial));
    editor.Apply(Command::MODE, int(Mode::RENDER));
    editor.Apply(Command::MATERIAL, 0);
    RenderScroll scroll;
    const auto   material = editor.Get();
    Require(CurrentRenderPane(material) == RenderPane::MATERIAL &&
                scroll.Activate(material, 90) == 0 && scroll.Activate(material, 420) == 420,
            "Material controls inherited a different workspace or lost their position");

    editor.Apply(Command::ADD_LIGHT, Lamp::SPOT);
    Require(CurrentRenderPane(editor.Get()) == RenderPane::LIGHT &&
                scroll.Activate(editor.Get(), 420) == 0,
            "The lamp inspector opened at the UV offset");
    editor.Apply(Command::CAMERA, 0);
    Require(CurrentRenderPane(editor.Get()) == RenderPane::CAMERA &&
                scroll.Activate(editor.Get(), 130) == 0,
            "The camera inspector inherited the lamp position");
    editor.Apply(Command::ENVIRONMENT, 0);
    Require(CurrentRenderPane(editor.Get()) == RenderPane::ENVIRONMENT &&
                scroll.Activate(editor.Get(), 20) == 0,
            "Environment and lamp settings shared a scroll position");
    Require(scroll.Activate(material, 80) == 420, "Returning to the material lost the UV position");

    auto other = material;
    other.selected_objects_.clear();
    Require(CurrentRenderPane(other) == RenderPane::SELECTION && scroll.Activate(other, 420) == 0,
            "Empty selection exposed a material");
    other.selected_objects_ = {0, 1};
    Require(CurrentRenderPane(other) == RenderPane::SELECTION && scroll.Activate(material, 0) == 420,
            "Multiple selection overwrote the UV position");

    other.tab_ = 2;
    for (const auto tier : {RenderTier::NORMAL, RenderTier::HIGH, RenderTier::TRACE}) {
        other.tier_ = tier;
        Require(scroll.Activate(other, 35) == 0, "A new render method inherited another offset");
    }
    other.tier_ = RenderTier::HIGH;
    Require(scroll.Activate(other, 92) == 35 && RenderScroll{}.Activate(material, 0) == 0,
            "Render scroll state was lost or shared with a second window");
}

/** @brief Verify fixed-point material edits, per-object memory and reversible changes. */
void TestFinishes() {
    using C = Channel;
    using K = FinishKind;
    AioModel editor;
    auto     state = editor.Get();
    state.objects_.resize(2);
    state.selected_objects_ = {0};
    editor.Restore(std::move(state));
    editor.Apply(Command::MODE, int(Mode::RENDER));
    Require(editor.Get().CanFinish(), "Render mode lost selection");
    {
        const auto original = editor.Get();
        Require(original.tier_ == RenderTier::NORMAL, "Editing should start in normal quality");
        editor.Apply(Command::RASTER_MSAA, 4);
        editor.Apply(Command::RASTER_SHADOWS, 0);
        editor.Apply(Command::RENDER, 1);
        Require(editor.Get().tier_ == RenderTier::HIGH && editor.Get().tab_ == 2, "High quality selection");
        editor.Apply(Command::HIGH_CONTACT, 0);
        editor.Apply(Command::HIGH_SHADOW_SIZE, 2048);
        editor.Apply(Command::HIGH_INDIRECT, 0);
        editor.Apply(Command::HIGH_REFLECTIONS, 0);
        editor.Apply(Command::TRACE, 0);
        editor.Apply(Command::TRACE_VIEWPORT, 0);
        editor.Apply(Command::TRACE_PREVIEW_SAMPLES, 8);
        editor.Apply(Command::RENDER, 0);
        editor.Apply(Command::RASTER_MSAA, 3);
        editor.Apply(Command::HIGH_SHADOW_SIZE, -1);
        const auto& controls = editor.Get();
        const auto& raster = controls.raster_;
        Require(controls.tab_ == 2 && controls.tier_ == RenderTier::NORMAL &&
                    raster.msaa_ == 4 && raster.shadows_ && raster.shadow_size_ == 2048 &&
                    !raster.indirect_ && !raster.contact_ && !raster.reflections_ &&
                    !controls.trace_preview_ && controls.samples_ == original.samples_ &&
                    controls.preview_samples_ == 8 && controls.lens_ == original.lens_ &&
                    controls.selected_objects_ == original.selected_objects_ &&
                    controls.Surface() == original.Surface(), "Independent render settings");
        DocumentItem changes(original,controls,{});
        Require(changes.Restore(controls,false).raster_ == original.raster_ &&
                    changes.Restore(original,true).raster_ == raster &&
                    !changes.Restore(original,true).trace_preview_, "Render preferences undo/redo");
        editor.Apply(Command::TRACE, 0);
        editor.Apply(Command::TRACE_PRESET, 2);
        editor.Apply(Command::RESOLUTION, 1);
        Require(editor.Get().tier_ == RenderTier::TRACE && editor.Get().tab_ == 2 &&
                    editor.Get().samples_ == 256 && editor.Get().bounces_ == 12 &&
                    editor.Get().resolution_ == 1, "Trace settings");
        editor.Apply(Command::MATERIAL, 0);
        Require(editor.Get().tier_ == RenderTier::TRACE && editor.Get().tab_ == 0,
                "Material panel switched render backend");
        editor.Apply(Command::FINISH_PICKER, int(C::EMISSION));
        editor.Apply(Command::FINISH_COLOR, 0xf56030);
        Require(editor.Get().Surface().Get(C::EMISSION_POWER) == 100,
                "New emission should be visible immediately");
        editor.Apply(Command::FINISH_VALUE, FinishEdit(C::EMISSION_POWER, 560));
        editor.Apply(Command::FINISH_MAP_MENU, int(C::EMISSION));
        editor.Apply(Command::FINISH_MAP, 2);
        const auto& finish = editor.Get().Surface();
        Require(finish.Get(C::EMISSION) == 0xf56030 && finish.Get(C::EMISSION_POWER) == 560 &&
                    finish.maps_[int(C::EMISSION)].kind_ == 2 &&
                    finish.Get(C::COLOR) == original.Surface().Get(C::COLOR),
                "Emission modified the albedo or lost its independent map");
        DocumentItem item(original, editor.Get(), {});
        Require(item.Restore(editor.Get(),false).Surface() == original.Surface() &&
                    item.Restore(original,true).Surface() == finish, "Emission undo and redo");
        editor.Restore(original);
    }
    {
        auto mixed = editor.Get();
        mixed.scene_extra_.insert(42);
        Require(!mixed.CanFinish(), "Mixed scene selection accepted a material edit");
    }
    const auto untouched = editor.Get().objects_[1].finishes_;
    const auto objects   = editor.Get().objects_;
    editor.Apply(Command::FINISH_COMPARE, 0);
    Require(editor.Get().finish_split_ == 500, "Split did not open centered");
    editor.Apply(Command::FINISH_SPLIT, 681);
    Require(
        editor.Get().finish_split_ == 681 && editor.Get().objects_ == objects,
        "Comparison changed the document");
    editor.Apply(Command::FINISH_COMPARE, 0);
    Require(!editor.Get().finish_split_, "Split still active");
    editor.Apply(Command::SAMPLES, 112);
    editor.Apply(Command::BOUNCES, 6);
    Require(editor.Get().samples_ == 112 && editor.Get().bounces_ == 6, "Trace slider values");
    editor.Apply(Command::FINISH_MENU, 0);
    editor.Apply(Command::FINISH_BROWSE, int(K::CLAY));
    Require(editor.Get().menu_ == Menu::FINISH_LIST && editor.Get().objects_ == objects &&
                editor.Get().PresetCandidate(2) == Recipe(K::CLAY, 2),
            "Browsing must leave the document untouched");
    editor.Apply(Command::DISMISS, 0);
    Require(!editor.Get().finish_library_ && editor.Get().objects_ == objects, "Stale preset family");
    editor.Apply(Command::FINISH_MENU, 0);
    editor.Apply(Command::FINISH_BROWSE, int(K::RESIN));
    editor.Apply(Command::PRESET, 1);
    Require(editor.Get().Surface() == Recipe(K::RESIN, 1), "Wrong family on preset acceptance");
    for (int i = 0; i < int(K::COUNT); ++i) {
        editor.Apply(Command::FINISH_KIND, i);
        for (int p = 0; p < 4; ++p) {
            editor.Apply(Command::PRESET, p);
            const auto& f = editor.Get().Surface();
            Require(f == Recipe(static_cast<K>(i), p), "Wrong material preset");
            for (int j = 0; j < int(C::COUNT); ++j) {
                const auto key = static_cast<C>(j);
                Require(
                    f.Get(key) >= Range(key).low_ && f.Get(key) <= Range(key).high_,
                    "Out-of-range preset");
            }
        }
    }
    editor.Apply(Command::PRESET, 2);
    Require(
        editor.Get().Surface().Get(C::COLOR) == 0x863f31 &&
            editor.Get().Surface().Number(C::ROUGH) == .76f,
        "Zisha color or calibration");
    editor.Apply(Command::FINISH_VALUE, FinishEdit(C::ROUGH, 61));
    Require(editor.Get().PresetCandidate(2).Get(C::ROUGH) == 61,
            "Hovering the current finish discarded its edits");
    editor.Apply(Command::PRESET, 2);
    Require(editor.Get().Surface().Get(C::ROUGH) == 61,"Reselecting the preset lost its edits");
    editor.Apply(Command::FINISH_RESET, 0);
    const auto beforeUV = editor.Get();
    auto mapped = beforeUV.Surface();
    for (auto key : {C::SCALE_U, C::SCALE_V, C::ROTATION}) {
        const int value = key == C::ROTATION ? 75 : (key == C::SCALE_U ? 250 : 125);
        editor.Apply(Command::FINISH_VALUE, FinishEdit(key, value));
        mapped.Set(key, value);
        Require(editor.Get().Surface() == mapped, "Mapping edit changed unrelated channels");
    }
    DocumentItem mapping(beforeUV, editor.Get(), {});
    Require(mapping.Restore(editor.Get(), false).Surface() == beforeUV.Surface() &&
                mapping.Restore(beforeUV, true).Surface() == mapped,
            "UV history");
    editor.Apply(Command::FINISH_VALUE, FinishEdit(C::COAT, 34));
    Require(editor.Get().Surface().Get(C::COATED), "Coat strength should activate the coating");
    editor.Apply(Command::FINISH_VALUE, FinishEdit(C::COAT, 0));
    Require(!editor.Get().Surface().Get(C::COATED), "Zero strength should remove the coating");
    const auto prior = editor.Get();
    editor.Apply(Command::FINISH_VALUE, FinishEdit(C::ROUGH, 47));
    DocumentItem change(prior, editor.Get(), {});
    const auto   restored = change.Restore(editor.Get(), false);
    Require(
        restored.Surface().Get(C::ROUGH) == 76 &&
            change.Restore(restored, true).Surface().Get(C::ROUGH) == 47,
        "Material history");
    editor.Apply(Command::FINISH_KIND, int(K::GLASS));
    editor.Apply(Command::FINISH_VALUE, FinishEdit(C::IOR, 152));
    editor.Apply(Command::FINISH_VALUE, FinishEdit(C::ABSORPTION, 83));
    Require(
        editor.Get().Surface().Number(C::IOR) == 1.52f &&
            editor.Get().Surface().Number(C::ABSORPTION) == 8.3f,
        "Fixed point input");
    editor.Apply(Command::FINISH_KIND, int(K::CLAY));
    Require(
        editor.Get().Surface().Get(C::ROUGH) == 47 &&
            editor.Get().objects_[1].finishes_ == untouched,
        "Independent material memory");
    editor.Apply(Command::FINISH_MAP_MENU, int(C::NORMAL));
    editor.Apply(Command::FINISH_MAP, 2);
    editor.Apply(Command::FINISH_COPY, 0);
    Require(editor.Select({{1}, false}), "Canvas material selection");
    editor.Apply(Command::FINISH_PASTE, 0);
    Require(editor.Get().Surface().maps_[int(C::NORMAL)].kind_ == 2, "Texture clipboard");
    editor.Apply(Command::FINISH_RESET, 0);
    Require(editor.Get().Surface().Get(C::ROUGH) == 76, "Reset edited preset");
    editor.Apply(Command::FINISH_SAMPLE, 0);
    Require(
        editor.Select({{0}, false}) && editor.Get().active_ == 1 &&
            editor.Get().Surface().Get(C::ROUGH) == 47 && !editor.Get().eyedropper_,
        "Material sampling replaced selection");
    Require(editor.Select({{}, false}) && !editor.Get().CanFinish(), "Empty canvas selection");
    const auto empty = editor.Get().objects_;
    editor.Apply(Command::FINISH_KIND, int(K::RESIN));
    Require(empty == editor.Get().objects_, "No-target material write");
    Require(
        editor.Select({{0, 1}, false}) && editor.Get().selected_objects_.size() == 2 &&
            !editor.Get().CanFinish(),
        "Render box selection collapsed to one material target");
    editor.Apply(Command::FINISH_VALUE, FinishEdit(C::SCALE_U, 310));
    Require(editor.Get().objects_ == empty, "UV edit leaked into a multi-selection");
    editor.Apply(Command::MODE, int(Mode::OBJECT));
    editor.Apply(Command::MODE, int(Mode::RENDER));
    Require(
        editor.Get().selected_objects_.size() == 2 && !editor.Get().CanFinish(),
        "Switching workspaces changed the material target");
    Require(
        editor.Select({{0}, true}) && editor.Get().CanFinish() && editor.Get().active_ == 1,
        "Shift deselection did not restore the remaining material");
    editor.Apply(Command::FINISH_COMPARE, 0);
    Require(
        editor.Select({{0}, true}) && !editor.Get().CanFinish() && !editor.Get().finish_split_,
        "Multi-selection retained a single-object comparison");
    editor.Apply(Command::ENVIRONMENT, 0);
    Require(
        editor.Select({{0}, false}) && editor.Get().CanFinish() && editor.Get().tab_ == 0,
        "Single pick did not restore the material tab");
}

/**
 * @brief Exercise repeat selection, mode isolation and local tool availability.
 */
void TestToolPolicy() {
    AioModel model;
    model.Apply(Command::ADD, 0);
    model.Apply(Command::ADD, 1);
    model.Apply(Command::SELECT, 0);
    Require(model.Get().AllMovableSelected(), "Select all omitted an unlocked object");
    model.Apply(Command::SELECT, 0);
    Require(model.Get().selected_objects_.empty(), "Repeated select all did not clear");
    const bool outline = model.Get().outline_;
    model.Apply(Command::TOOLS, 0);
    Require(model.Get().snap_mm_ && model.Get().outline_ == outline, "Snap changed wire overlay");
    auto state = model.Get();
    for (int i = 0; i < static_cast<int>(kRailTools.size()); ++i) {
        const auto& item = kRailTools[i];
        state.tool_      = item.tool_;
        Require(
            ActiveRailRow(state) == i && RailShortcut(state, item.key_[0]) == item.tool_ &&
                RailShortcut(state, item.key_[0] + 32) == item.tool_,
            "Rail key and indicator diverged");
    }
    model.Apply(Command::MODE, int(Mode::RENDER));
    model.Apply(Command::OBJECT_ALL, 0);
    Require(model.Get().AllMovableSelected(), "Render select all did not select visible meshes");
    model.Apply(Command::OBJECT_INVERT, 0);
    Require(model.Get().selected_objects_.empty(), "Render inverse selection kept all meshes");
    for (const auto& item : kRailTools) {
        Require(RailShortcut(model.Get(), item.key_[0]) == item.tool_,
                "Render shortcut differs from the object viewport");
    }
    model.Apply(Command::TOOL, int(ViewportTool::HAND));
    Require(model.Get().HandActive() && !model.Get().ObjectReady() && model.Get().ViewportReady(),
            "Render pan changed the workspace");
    model.Apply(Command::LIGHT_GUIDES, 0);
    Require(!model.Get().ShowLightGuides(), "Render guides did not hide");
    model.Apply(Command::TOOL, int(ViewportTool::MOVE));
    Require(model.Get().ShowLightGuides(), "Move tool left the gizmo hidden");
    state.mode_      = Mode::EDIT;
    state.selection_ = 0;
    state.parts_     = {1};
    state.tool_      = ViewportTool::SCALE;
    Require(
        ActiveRailRow(state) == 2 && !RailShortcut(state, 'R') && !RailShortcut(state, 'S') &&
            !RailShortcut(state, 'T'),
        "Single-point tools disagree with gizmo");
    state.parts_.push_back(2);
    Require(
        ActiveRailRow(state) == 4 && RailShortcut(state, 'Q') == ViewportTool::SELECT &&
            RailShortcut(state, 'w') == ViewportTool::MOVE &&
            RailShortcut(state, 'e') == ViewportTool::ROTATE &&
            RailShortcut(state, 'R') == ViewportTool::SCALE,
        "Scale selection lost");
    state.handle_tool_ = MeshHandle::EXTRUDE;
    Require(ActiveRailRow(state) < 0, "Two active tools");
    state.mode_ = Mode::SCULPT;
    Require(!RailShortcut(state, 'S'), "Object shortcut stole sculpt input");
}

/**
 * @brief Sweep each brush and editable handle through ordinary tool changes.
 */
void TestToolContinuity() {
    AioModel editor;
    editor.Apply(Command::MODE, static_cast<int>(Mode::SCULPT));
    /*
     * Each newly selected tool must start with the values set on the previous tool.
     * Revisiting a tool must also use the latest pair, even when its own profile exists.
     */
    const auto count = static_cast<int>(kBrushes.size());
    for (int i = 0; i < count; ++i) {
        editor.Apply(Command::BRUSH, i);
        if (i > 0) {
            Require(
                editor.Get().radius_ == 30 + i - 1 && editor.Get().strength_ == 10 + i - 1,
                "A new tool replaced the shared sculpt controls");
        }
        editor.Apply(Command::BRUSH_RADIUS, 30 + i);
        editor.Apply(Command::BRUSH_STRENGTH, 10 + i);
    }
    const int radius   = editor.Get().radius_;
    const int strength = editor.Get().strength_;
    for (int i = count - 1; i >= 0; --i) {
        editor.Apply(Command::BRUSH, i);
        const auto& state = editor.Get();
        Require(
            state.brush_ == i && state.radius_ == radius && state.strength_ == strength,
            "A saved tool profile replaced the shared sculpt controls");
        auto held = state;
        held.TemporarySmooth();
        Require(
            held.brush_ == 0 && held.radius_ == radius && held.strength_ == strength &&
                state.brush_ == i,
            "Temporary smooth corrupted current tool");
        if (i != 37) {
            editor.Apply(Command::TOGGLE_MASK, 0);
            editor.Apply(Command::TOGGLE_MASK, 0);
            Require(
                editor.Get().brush_ == i && editor.Get().radius_ == radius &&
                    editor.Get().strength_ == strength,
                "Returning from mask changed the active brush or shared controls");
        }
    }
    editor.Apply(Command::MODE, static_cast<int>(Mode::EDIT));
    for (const auto handle :
         {MeshHandle::BEVEL,
          MeshHandle::ROUND,
          MeshHandle::EXTRUDE,
          MeshHandle::INSET,
          MeshHandle::LOOP_CUT}) {
        auto source       = editor.Get();
        source.selection_ = (handle == MeshHandle::EXTRUDE || handle == MeshHandle::INSET) ? 2 : 1;
        source.parts_     = {5, 9};
        editor.Restore(source);
        editor.Apply(Command::MESH_HANDLE, static_cast<int>(handle));
        Require(
            editor.Get().handle_tool_ == handle && ActiveRailRow(editor.Get()) < 0,
            "Topology handle failed to replace the active transform tool");
        editor.Apply(Command::TOOL, static_cast<int>(ViewportTool::MOVE));
        Require(
            editor.Get().handle_tool_ == MeshHandle::NONE && editor.Get().parts_ == source.parts_ &&
                ActiveRailRow(editor.Get()) == 2,
            "Toolbar switch lost component selection");
    }
}

/**
 * @brief Check both ruler gestures, missed targets and fractional rotated constraints.
 */
void TestMeasurement() {
    for (float x : {5.f, 100.f, 296.f}) {
        const auto label = Ruler::LabelOrigin({x, 75}, {x, 205}, {300, 280});
        Require(
            label && ((*label)[0] > x + 5 || (*label)[0] + Ruler::kLabelWidth < x - 5) &&
                (*label)[0] >= 8 && (*label)[0] + Ruler::kLabelWidth <= 292,
            "Vertical ruler collided with its label");
    }
    const auto label = Ruler::LabelOrigin({30, 26}, {220, 26}, {300, 280});
    Require(label && (*label)[1] > 26, "Top-edge readout did not flip");
    Require(!Ruler::LabelOrigin({-50, 20}, {-100, 150}, {300, 280}), "Offscreen readout");
    Ruler              ruler;
    const Ruler::Point a{.25f, 0, 1};
    const Ruler::Point b{3.25f, -4, 13};
    ruler.Press(a);
    ruler.Track(b, false);
    Require(ruler.Pending() && ruler.Distance() == 13, "Ruler world preview");
    ruler.Track({}, false);
    Require(ruler.Pending() && !ruler.End(), "Miss left a stale value");
    ruler.Press(b);
    ruler.Track(a, true);
    Require(!ruler.Pending() && ruler.Distance() == 13, "Second click failed to pin");
    ruler.Press(b);
    ruler.Track(a, true);
    Require(!ruler.Pending() && ruler.Distance() == 13 && ruler.Start() == b, "Drag failed to pin");
    ruler.Press({});
    Require(!ruler.Start() && !ruler.End(), "Background retained measurement");
    const auto snapped = SnapTravel(a, {1.45f, 1.6f, 1});
    Require(
        std::abs(snapped[0] - 1.45f) < 1.e-5f && std::abs(snapped[1] - 1.6f) < 1.e-5f,
        "Rotated constraint moved off axis");
    Require(
        SnapTravel(a, {.74f, 0, 1}) == a && SnapTravel(a, {-.35f, 0, 1})[0] == -.75f,
        "Snap drifted away from press origin");
}

/**
 * @brief Verify that Shift scales only subsequent drag samples, even across release.
 */
void TestHandleMotion() {
    const ContactDial ring{{80, 90}};
    Require(ring.Hit({80, 54}) && ring.Hit({116, 90}) && !ring.Hit({80, 90}) &&
                !ring.Hit({80, 63}) && !ring.Hit({80, 46}), "contact ring hit band");
    ContactTurn turn;
    turn.StartAngle(ring.center_, {80, 54}, 30.);
    Require(std::abs(turn.Move({55, 65}, false, false) - 75.) < .0001,
            "45 degree turn adds 45 degrees independent of setback");
    Require(std::abs(turn.Move({80, 54}, true, false) - 70.5) < .0001,
            "angle ring precision reversal");
    turn.Start(ring.center_, {80, 54}, 8., 8.);
    const auto more = turn.Move({60, 55}, false, false);
    Require(more > 8. && std::abs(turn.Move({80, 54}, false, false) - 8.) < 1.e-5,
            "contact ring reversible rotation");
    const double fine = turn.Move({60, 55}, true, false);
    Require(std::abs(std::atan2(fine, 8.) - std::atan(1.) -
                     .1 * (std::atan2(more, 8.) - std::atan(1.))) < 1.e-7,
            "contact ring Shift scales angular increments");
    // Plasticity desktop, 2x screenshot. Each stroke starts at the same
    // cardinal point. Allow the measured pivot to be off by a pixel.
    auto stroke = [&](double width, double first, double second, double expected,
                      bool right, float step) {
        const auto from = right ? glm::vec2(36, 0) : glm::vec2(0, -36);
        const auto to = from + (right ? glm::vec2(0, step) : glm::vec2(step, 0));
        turn.Start({}, from, first, second, width / 1970.);
        const double actual = turn.Move(to, false, false);
        Require(std::abs(std::atan2(actual, first) - std::atan2(expected, first)) < .002,
                "contact rotation follows measured section angle within 0.115 degrees");
    };
    stroke(2350, 30, 28.625, 36.098, false, -5);
    stroke(2350, 30, 36.098, 45.993, false, -5);
    stroke(2350, 30, 45.993, 60.168, false, -5);
    stroke(2350, 30, 60.168, 82.932, false, -5);
    stroke(2350, 30, 9.23, 15.01, true, -5);
    stroke(2350, 12, 12, 9.461, false, 5);
    stroke(2350, 12, 9.461, 7.354, false, 5);
    stroke(2780, 30, 30, 36.522, false, -5);
    stroke(2780, 30, 36.522, 44.811, false, -5);
    stroke(2780, 30, 44.805, 30.005, true, 5);
    stroke(2780, 30, 30.005, 20.094, true, 5);
    turn.Start({}, {0, -36}, .1, .1);
    Require(std::abs(turn.Move({12, -36}, false, false) - .05) < 1.e-8,
            "small contact ratios do not depend on a one millimeter floor");
    turn.Start({}, {0, -36}, 5., 5.);
    Require(turn.Move({-36, 0}, false, false) == 1.e6 &&
                turn.Move({-36, -1}, false, false, 40.) < 40.,
            "tangent pole stops and reverses from accepted distance");
    turn.StartAngle({}, {0, -36}, 80.);
    Require(turn.Move({-36, 0}, false, true) == 89.999 &&
                turn.Move({-36, -1}, false, false) < 89.999, "angle upper stop releases");
    turn.Start({}, {0, -36}, 5., 3.);
    Require(turn.Move({0, 36}, false, false) == 3., "skipped center sample cannot flip");
    turn.Start(ring.center_, {44, 89}, 8., 8.);
    Require(std::abs(std::atan2(turn.Move({44, 91}, false, false), 8.) -
                     std::atan(1.) - 2. * std::atan(1. / 36.)) < 1.e-7,
            "contact ring crosses the angle seam");
    const auto center = turn.Move({80, 90}, false, false);
    Require(turn.Move({116, 90}, false, false) == center, "dead center does not flip");
    Require(turn.Move({116, 91}, false, false, 40.) < 40., "reverse after delayed contact limit");
    Require(turn.Move({116, 120}, false, false, .001) == .001 &&
                turn.Move({116, 119}, false, false) > .001, "contact lower limit recovery");
    HandleMotion motion;
    motion.Start({80, 90});
    auto point = motion.Move({100, 120}, false);
    Require(point.x_ == 100 && point.y_ == 120, "initial drag lagged");
    point = motion.Move({150, 100}, true);
    Require(point.x_ == 105 && point.y_ == 118, "fine drag gain");
    point = motion.Move({150, 100}, false);
    Require(point.x_ == 105 && point.y_ == 118, "Shift release changed the transform");
    point = motion.Move({145, 102}, false);
    Require(point.x_ == 100 && point.y_ == 120, "normal speed did not resume");
    motion.Rebase({80, 90});
    point = motion.Move({144, 102}, false);
    Require(point.x_ == 79 && point.y_ == 90, "first inward pixel lost after a delayed stop");
    motion.Rebase({80, 90});
    point = motion.Move({144, 102}, false);
    Require(point.x_ == 80 && point.y_ == 90, "release moved the clamped grip");
    motion.Start({4, 2});
    point = motion.Move({4, 2}, true);
    Require(point.x_ == 4 && point.y_ == 2, "next drag inherited fine offset");
}

/** @brief Every tab has a hit region, including both ends of a heavily compressed strip. */
void TestTabStrip() {
    for (const float room : {1420.f, 540.f, 793.5f, 1840.f}) {
        float last = 196;
        for (const int total : {1, 2, 7, 15, 35, 100, 1000}) {
            const auto lane = TabLayout::Fit(159, room, total, total / 2);
            Require(lane.count_ == total && lane.width_ > 0 && lane.width_ <= last, "hidden tab");
            Require(lane.Left(total) <= 159 + room + .01f, "covered window controls");
            Require(lane.Insertion(-800) == 0 && lane.Insertion(5000) == total, "drop bounds");
            Require(lane.Hit(158) == -1 && lane.Hit(lane.Left(total)) == -1, "edge hit");
            Require(lane.HitTab(161, -1) == -1, "outside strip");
            Require(lane.HitTab(161, kTabHeight) == -1, "toolbar started a tab drag");
            for (int i = 0; i < total; ++i) {
                const float center = lane.Left(i) + lane.Width(i) / 2;
                for (float y : {0.f, 5.f, 8.f, 23.f, kTabHeight - .5f}) {
                    Require(lane.HitTab(center, y) == i, "tab press leaked into window dragging");
                }
                Require(lane.Insertion(lane.Left(i)) == i, "incorrect insertion point");
            }
            last = lane.width_;
        }
    }
}

/**
 * @brief Check horizontal sorting, compressed neighbours and symmetric tear-off.
 */
void TestTabDrag() {
    for (float press : {0.f, 6.f, 9.f, 20.f, 41.f, 42.99f}) {
        for (float direction : {-1.f, 1.f}) {
            Require(!TabLayout::ShouldDetach(press, press + direction * 42), "premature tear-off");
            const float detached = press + direction * kTabHeight;
            Require(TabLayout::ShouldDetach(press, detached), "missed tear-off");
            Require(!TabLayout::ShouldReattach(detached), "stationary drag remounted itself");
        }
    }
    Require(TabLayout::ShouldReattach(22), "missed return to original strip");
    for (int total : {2, 3, 12, 54, 1000}) {
        const auto lane = TabLayout::Fit(159, 675, total, 1);
        /*
         * Use one immutable press layout while the document order changes.
         * Both reversals and an overshoot must resolve to the same slot as a
         * direct drag, including the compressed strip's wider active page.
         */
        for (int destination : {0, total - 1, total / 2, 0, 1}) {
            const float left = lane.left_ + destination * lane.width_;
            Require(lane.Destination(1, left) == destination, "live tab order drifted");
        }
        for (int slot = 0; slot <= total; ++slot) {
            const auto preview = lane.WithIncoming(slot);
            const auto result  = TabLayout::Fit(159, 675, total + 1, slot);
            Require(preview.count_ == total + 1 && preview.active_ == slot, "wrong drop slot");
            Require(
                preview.Left(slot) == result.Left(slot) &&
                    preview.Width(slot) == result.Width(slot),
                "drop preview jumps on release");
            Require(preview.Left(total + 1) <= 834.001f, "preview overlaps strip controls");
            Require(preview.Width(slot) >= 116, "incoming title collapsed");
            Require(lane.count_ == total && lane.active_ == 1, "preview changed target");
            const float centre = preview.Left(slot) + preview.Width(slot) * .5f;
            Require(lane.IncomingSlot(centre) == slot, "preview missed future centre");
            Require(lane.IncomingSlot(centre, total - slot) == slot, "fast reversal stuck");
            if (slot > 0) {
                const float edge   = centre - preview.width_ * .5f;
                const float jitter = std::min(1.f, preview.width_ * .04f);
                Require(lane.IncomingSlot(edge - jitter, slot) == slot, "leftward landing jitter");
                Require(
                    lane.IncomingSlot(edge + jitter, slot - 1) == slot - 1,
                    "rightward landing jitter");
            }
        }
        for (int i = 0; i < total; ++i) {
            Require(lane.SortSlot(i, lane.Left(i)) == i, "vertical movement reordered tab");
            Require(lane.SortSlot(i, -500) == 0, "missed left edge");
            Require(lane.SortSlot(i, 1400) == (i == total - 1 ? i : total), "missed right edge");
            if (i + 1 < total) {
                const float step = lane.Width(i + 1);
                Require(lane.SortSlot(i, lane.Left(i) + step * .49f) == i, "early right swap");
                Require(lane.SortSlot(i, lane.Left(i) + step * .51f) == i + 2, "late right swap");
                Require(lane.Shift(i + 1, i, i + 2) == -lane.Width(i), "wrong right shift");
                const float edge   = lane.Left(i) + step * .5f;
                const float jitter = std::min(1.f, lane.width_ * .04f);
                Require(lane.Destination(i, edge - jitter, i + 1) == i + 1, "jitter on return");
                Require(lane.Destination(i, lane.Left(i), i + 1) == i, "reverse stuck");
            }
            if (i > 0) {
                const float step = lane.Width(i - 1);
                Require(lane.SortSlot(i, lane.Left(i) - step * .49f) == i, "early left swap");
                Require(lane.SortSlot(i, lane.Left(i) - step * .51f) == i - 1, "late left swap");
                Require(lane.Shift(i - 1, i, i - 1) == lane.Width(i), "wrong left shift");
            }
        }
    }
}

/**
 * @brief Sweep the camera through diagonal overlaps and both poles of every axis.
 */
void TestGizmoProjection() {
    /*
     * At a diagonal, X and Z share a pixel. Crossing to the other side
     * must reverse their stacking order without nudging either endpoint.
     */
    for (const bool xNear : {false, true}) {
        const auto basis   = BasisFor({xNear ? 90.f : -90.f, xNear ? 135.f : 45.f, 1});
        const auto offsets = ProjectAxes(basis);
        const auto order   = AxisOrder(basis);
        Require(
            std::hypot(offsets[0].x_ - offsets[2].x_, offsets[0].y_ - offsets[2].y_) < .001f,
            "X and Z repelled at a shared projection");
        const auto x = std::find(order.begin(), order.end(), 0);
        const auto z = std::find(order.begin(), order.end(), 2);
        Require((x > z) == xNear, "Incorrect visible axis at X/Z overlap");
    }
    for (int polar = -180; polar <= 180; ++polar) {
        for (int heading = 0; heading < 360; ++heading) {
            const auto          basis    = BasisFor({float(heading), float(polar), 1});
            const auto          offsets  = ProjectAxes(basis);
            const auto          order    = AxisOrder(basis);
            float               previous = -1.001f;
            std::array<bool, 6> seen{};
            for (const auto index : order) {
                const float depth = index < 3 ? basis.eye_[index] : -basis.eye_[index - 3];
                Require(!seen[index] && depth >= previous, "Incorrect gizmo depth order");
                seen[index] = true;
                previous    = depth;
            }
            for (int i = 0; i < 3; ++i) {
                const auto a = offsets[i];
                Require(std::hypot(a.x_, a.y_) <= kAxisLength + .001f, "Clipped axis target");
                Require(
                    std::abs(a.x_ - basis.right_[i] * kAxisLength) < .001f &&
                        std::abs(a.y_ + basis.up_[i] * kAxisLength) < .001f,
                    "Axis endpoint displaced from camera projection");
            }
        }
    }
}

/**
 * @brief Verify gestures, undo branches and action routes in two concurrent documents.
 */
void TestDocuments() {
    XOS::Common::RunLoop loop(16);
    auto                 first  = std::make_shared<WindowEvents>(loop.GetTaskRunner());
    auto                 second = std::make_shared<WindowEvents>(loop.GetTaskRunner());
    SphericalCamera      a(first);
    SphericalCamera      b(second);
    int                  updates    = 0;
    int                  unexpected = 0;
    const auto           listen = first->Subscribe<CameraChanged>([&](const CameraChanged& event) {
        Require(event.Data().IsReadOnly() && event.Read() == a.Get(), "Invalid camera snapshot");
        ++updates;
    });
    const auto           other =
        second->Subscribe<CameraChanged>([&](const CameraChanged&) { ++unexpected; });
    const auto otherActions = ListenActions(*second, [&](Command, int) { ++unexpected; });
    int        mode         = 0;
    const auto sender       = ActionPublisher(first);
    {
        const auto actions = ListenActions(*first, [&](Command command, int value) {
            Require(command == Command::MODE, "Wrong action");
            mode = value;
        });
        sender(Command::MODE, 2);
    }
    sender(Command::MODE, 3);
    Require(mode == 2, "Listener lifetime");
    a.Begin();
    a.Orient(10, 12);
    a.Orient(20, 24);
    a.Finish();
    Require(updates == 2 && a.Restore(false) && a.Get() == OrbitPose{}, "Drag undo");
    Require(!a.Restore(false) && a.Restore(true) && a.Get() == OrbitPose{20, 24, 1}, "Drag redo");
    a.Step(.9f);
    Require(a.Restore(false), "Step undo");
    a.Orient(190, 240);
    Require(!a.Restore(true) && a.Get() == OrbitPose{-170, -120, 1}, "Bounds or redo branch");
    a.SetZoom(2);
    a.Orient(std::numeric_limits<float>::infinity(), 0);
    Require(a.Get() == OrbitPose{-170, -120, OrbitPose::kMinRadius}, "Zoom limit or invalid input");
    a.Reset();
    a.ClearHistory();
    Require(a.Get() == OrbitPose{} && !a.Restore(false), "History boundary");
    Require(!unexpected && b.Get() == OrbitPose{} && !b.Restore(false), "Cross-window delivery");
}

/** @brief Automatic output names track scope until the user edits the field. */
void TestExportScope() {
    ExportModel model;
    model.visible_count_ = 3;
    model.scene_name_ = "Assembly";
    model.selection_name_ = "Bolt";
    model.SelectScope(true);
    Require(!model.selected_ && model.name_ == "Assembly", "Empty export scope");
    model.selected_count_ = 1;
    model.SelectScope(true);
    Require(model.name_ == "Bolt" && model.CanSave(), "Single item name");
    model.ReadName("Bolt");
    model.SelectScope(false);
    Require(model.name_ == "Assembly", "Scene name did not follow scope");
    model.ReadName("Prototype");
    model.SelectScope(true);
    model.SelectScope(false);
    Require(model.name_ == "Prototype", "Lost the custom output name");
}

/**
 * @brief Verify that a contact cannot both zoom and edit a mesh.
 */
void TestEditScroll() {
    using Source = XOS::UI::PointerEvent::ScrollSource;
    using Phase  = XOS::UI::PointerEvent::ScrollPhase;
    EditScroll scroll;
    XOS::UI::PointerEvent event{};
    event.scroll_source_ = Source::PRECISE;
    event.scroll_phase_  = Phase::BEGAN;
    event.scroll_y_      = -16;
    Require(scroll.Step(event, true) == 0, "First half step leaked to zoom");
    event.scroll_phase_ = Phase::CHANGED;
    Require(scroll.Step(event, false) == 1, "Lost cut capture outside the strip");
    scroll.Interrupt();
    event.scroll_y_ = -64;
    Require(scroll.Step(event, true) == 0, "Previous gesture edited a newly armed tool");
    event.scroll_phase_ = Phase::ENDED;
    Require(scroll.Step(event, false) == 0, "Release zoomed after a cut");
    event.scroll_source_ = Source::MOMENTUM;
    event.scroll_phase_  = Phase::BEGAN;
    Require(scroll.Step(event, false) == 0, "Momentum changed cuts or zoom");
    event.scroll_source_ = Source::PRECISE;
    Require(!scroll.Step(event, false), "New camera gesture captured");
    event.scroll_phase_ = Phase::CHANGED;
    Require(!scroll.Step(event, true), "Crossing a strip stole camera input");
    event.scroll_source_ = Source::WHEEL;
    event.scroll_phase_  = Phase::NONE;
    Require(scroll.Step(event, true) == 1 && !scroll.Step(event, false),
            "Discrete detents inherited an old owner");
}

/**
 * @brief Exercise truncation, independent cursors, branch cuts and catalog matching.
 */
void TestHistory() {
    History<int> saved(3);
    saved.Push(1, false);
    saved.Push(2);
    Require(saved.Dirty() && saved.Step(false) && !saved.Dirty(), "Undo to initial mesh");
    Require(saved.Step(true) && saved.Dirty(), "Redo to sculpted mesh");
    saved.MarkSaved();
    saved.Push(3, false);
    saved.Push(4);
    Require(saved.Dirty() && saved.Step(false) && !saved.Dirty(), "Saved contact lost on pruning");
    Require(
        saved.Step(false) && !saved.Dirty() && saved.Step(false) && saved.Dirty(),
        "Navigation confused the clean state");
    saved.Push(5);
    Require(saved.Dirty() && !saved.CanRedo(), "New branch reused saved revision");
    saved.Clear();
    saved.MarkSaved(true);
    saved.Push(6);
    Require(saved.Step(false) && saved.Dirty(), "Recovered draft treated as a saved file");
    saved.MarkSaved();
    saved.SetLimit(0);
    saved.Push(7);
    Require(saved.Dirty() && !saved.CanUndo(), "Disabled undo lost dirty flag");

    /*
     * Model an undo followed by camera and pane gestures. Neither the
     * document revision nor the pending mesh redo may change.
     */
    History<int> review(2);
    review.Push(10);
    review.MarkSaved();
    review.Push(20);
    Require(*review.Step(false) == 20, "Undo model before inspection");
    for (int i = 0; i < 70; ++i) {
        review.Push(100 + i, false);
    }
    Require(!review.Dirty() && review.Peek(true) && *review.Peek(true) == 20,
            "View gestures destroyed the pending mesh redo");
    Require(*review.Step(true) == 20 && review.Dirty(), "Redo after camera motion");
    Require(*review.Step(false) == 20 && *review.Step(false) == 169 &&
                *review.Step(false) == 168 && !review.Dirty(),
            "View history did not remain independently reversible");
    Require(*review.Step(false) == 10 && !review.CanUndo(), "Lost the first model edit");
    review.Push(30, false);
    Require(*review.Step(true) == 10 && *review.Step(true) == 20,
            "Multiple model redos did not survive navigation");
    Require(*review.Step(false) == 20, "Could not undo second edit");
    review.Push(40);
    Require(!review.CanRedo() && review.Dirty(), "New model edit kept obsolete redo");
    review.Clear();
    review.Push(1, false);
    review.Push(2);
    review.Push(3);
    review.SetLimit(1);
    Require(*review.Step(false) == 3 && !review.CanUndo(), "Stale pick survived eviction");

    History<int> first(2);
    History<int> second;
    Require(!first.Step(false) && !first.Step(true), "Empty stack");
    first.Push(1);
    first.Push(2);
    first.Push(3);
    Require(
        *first.Step(false) == 3 && *first.Step(false) == 2 && !first.CanUndo(),
        "Timeline capacity");
    Require(*first.Step(true) == 2 && first.CanRedo() && !second.CanUndo(), "Timeline isolation");
    first.Push(4);
    Require(!first.CanRedo() && *first.Step(false) == 4, "Stale redo branch");
    first.SetLimit(0);
    first.Push(5);
    Require(!first.CanUndo() && !first.CanRedo(), "Disabled history retained data");
    Require(
        CatalogFor("zh_HK.UTF-8") == "zh-Hant" && CatalogFor("de-AT") == "de" &&
            CatalogFor("es-419") == "es" && CatalogFor("fr_CA.UTF-8") == "fr" &&
            CatalogFor("ko-KR") == "ko" && CatalogFor("it-IT") == "it",
        "Language matching");
    AioModel document;
    document.Apply(Command::ADD, 4);
    Require(document.Get().objects_.back().generator_.has_value(), "Missing generator");
    const State before = document.Get();
    document.Apply(Command::CONVERT_MESH, 0);
    Require(!document.Get().objects_.back().generator_, "Conversion retained generator");
    document.Restore(before);
    Require(
        document.Get().objects_.back().generator_ == before.objects_.back().generator_,
        "Undo conversion lost parameters");
}

/**
 * @brief Check default retention and resource lifetime on every disposal path.
 */
void TestHistoryLifetime() {
    using Payload = std::shared_ptr<int>;
    std::weak_ptr<int> probe;
    {
        History<Payload> history;
        history.Push(std::make_shared<int>(0));
        probe = *history.Step(false);
        static_cast<void>(history.Step(true));
        for (int i = 1; i <= 64; ++i) {
            history.Push(std::make_shared<int>(i));
        }
        Require(probe.expired(), "Capacity eviction retained the oldest payload");
        for (int i = 64; i > 0; --i) {
            const auto* item = history.Step(false);
            Require(item && **item == i, "Default history must keep 64 edits");
            probe = *item;
        }
        Require(!history.CanUndo() && !probe.expired(), "Redo lost its payload");
        history.Push(std::make_shared<int>(65));
        Require(probe.expired() && !history.CanRedo(), "Abandoned redo retained payload");
        probe = *history.Step(false);
        history.SetLimit(0);
        Require(probe.expired(), "Reducing capacity retained redo");
        history.SetLimit(64);
        history.Push(std::make_shared<int>(66));
        probe = *history.Step(false);
        history.Clear();
        Require(probe.expired(), "Reset retained redo");
        history.Push(std::make_shared<int>(67));
        probe = *history.Step(false);
    }
    Require(probe.expired(), "Window destruction retained payload");
}

/**
 * @brief Replay insertions, selections and isolated object changes in a long scene.
 */
void TestDocumentHistory() {
    State before;
    before.objects_.resize(1024);
    before.objects_[3].name_ = "original";
    auto after               = before;
    after.objects_.push_back({.name_ = "appended"});
    after.active_           = 1024;
    after.selected_objects_ = {1024};
    const DocumentItem append(before, after, ModelImport{});
    Require(
        append.Restore(after, false) == before && append.Restore(before, true) == after,
        "Insertion changed neighboring rows");
    auto modified                      = after;
    modified.objects_[192].hidden_     = true;
    modified.objects_[787].locked_     = true;
    modified.objects_[1024].generator_ = DefaultPrimitive(0, 100);
    const DocumentItem edit(after, modified, {});
    Require(
        edit.Restore(modified, false) == after && edit.Restore(after, true) == modified,
        "Row deltas lost settings");
    auto selected              = modified;
    selected.selected_objects_ = {3, 1024};
    const DocumentItem select(modified, selected, {});
    Require(
        select.Restore(selected, false) == modified && select.Restore(modified, true) == selected,
        "Selection changed scene metadata");
}

/**
 * @brief Require refresh-independent damping through multiple revolutions.
 */
void TestOrbitMotion() {
    OrbitMotion slow;
    OrbitMotion fast;
    slow.Aim(2.25f, -3.5f);
    fast.Aim(2.25f, -3.5f);
    float previous = 0;
    for (int i = 0; i < 60; ++i) {
        const auto a = slow.Advance(1. / 60);
        static_cast<void>(fast.Advance(1. / 120));
        const auto b = fast.Advance(1. / 120);
        Require(
            std::abs(a[0] - b[0]) < .00001f && std::abs(a[1] - b[1]) < .00001f,
            "Refresh dependent drag");
        Require(a[0] >= previous && a[0] <= 2.25f && a[1] >= -3.5f, "Rotation reversed");
        if (i == 0) {
            Require(a[0] > 0 && a[0] < 2.25f, "Missing damping");
        }
        previous = a[0];
    }
    Require(fast.Settled() && slow.Settled() && previous == 2.25f, "Motion never settled");
    slow.Aim(-1, 0);
    Require(!slow.Settled() && slow.Advance(.01)[0] < previous, "Reversing direction");
}

/**
 * @brief Check wheel damping, accumulation, reversal and clamped endpoints.
 */
void TestZoomMotion() {
    ZoomMotion slow;
    ZoomMotion fast;
    slow.Scroll(24);
    slow.Scroll(24);
    fast.Scroll(48);
    float previous = .5f;
    for (int i = 0; i < 60; ++i) {
        const auto a = slow.Advance(1. / 60);
        static_cast<void>(fast.Advance(1. / 120));
        const auto b = fast.Advance(1. / 120);
        Require(a <= previous && std::abs(a - b) < 1.e-6f, "Wheel refresh or accumulation");
        if (i == 0) {
            Require(a < .5f && !slow.Settled(), "Wheel stepped without damping");
        }
        previous = a;
    }
    Require(fast.Settled() && slow.Settled(), "Wheel never settled");
    Require(
        std::abs(OrbitPose::RadiusAtZoom(previous) - std::exp(.15)) < 1.e-6,
        "Wheel sensitivity changed");
    slow.Scroll(-90);
    const auto mid = slow.Advance(.01);
    slow.Scroll(1);
    Require(slow.Advance(.01) < mid, "Wheel coasted after reversal");
    const int toLimit = int(std::ceil(2 * std::log(OrbitPose::kMaxRadius))) + 1;
    for (int i = 0; i < toLimit; ++i) {
        slow.Scroll(500);
    }
    Require(slow.Advance(1) == 0, "Wheel overshot limit");
    slow.Scroll(-5);
    Require(slow.Advance(.01) > 0, "Wheel stuck at limit");
    Require(
        OrbitPose::RadiusAtZoom(0) == 1000.f && OrbitPose::RadiusAtZoom(.5f) == 1.f &&
            OrbitPose::RadiusAtZoom(1) == .01f,
        "Incorrect camera limits");
    for (int i = 0; i < 32; ++i) {
        slow.Scroll(-500);
    }
    Require(slow.Advance(1) == 1.f, "Wheel did not reach the near limit");
    slow.Scroll(5);
    Require(slow.Advance(.01) < 1.f, "Wheel stuck at near limit");
    ZoomMotion crossing;
    crossing.Scroll(-48);
    Require(
        std::abs(OrbitPose::RadiusAtZoom(crossing.Advance(1)) - std::exp(-.15)) < 1.e-6,
        "Near-side wheel sensitivity changed");
    crossing.Scroll(96);
    Require(
        std::abs(OrbitPose::RadiusAtZoom(crossing.Advance(1)) - std::exp(.15)) < 1.e-6,
        "Wheel changed speed across the fitted view");
    for (int i = 0; i <= 1000; ++i) {
        OrbitPose pose;
        pose.radius_ = OrbitPose::RadiusAtZoom(i / 1000.f);
        Require(std::abs(pose.Zoom() - i / 1000.f) < 1.e-6f, "Asymmetric slider round trip");
    }
}

/**
 * @brief A linked resize uses the gesture's original proportions and remains local to its tab.
 */
void TestProportionalScale() {
    using Triplet = std::array<float, 3>;
    constexpr Triplet before{1.5f, .25f, 2.f};
    constexpr Triplet extents{20.f, 120.f, 5.f};
    const auto        result = ProportionalScale(before, extents, 1, .5f);
    Require(result && *result == Triplet{3, .5f, 4}, "Linked resize flattened the starting ratio");
    Require(
        ProportionalScale(before, extents, 2, 2) == before, "Ratio did not return to its origin");
    Require(
        !ProportionalScale(before, extents, 0, -1) && !ProportionalScale(before, extents, 3, 1) &&
            !ProportionalScale(before, extents, 1, std::numeric_limits<float>::max()),
        "A bad axis or overflowing linked scale reached the renderer");
    AioModel first, other;
    first.Apply(Command::TRANSFORM_LINK, 0);
    Require(
        first.Get().scale_linked_ && !other.Get().scale_linked_,
        "Scale link leaked to another document");
    first.Apply(Command::TRANSFORM_LINK, 0);
    Require(!first.Get().scale_linked_, "Cannot release linked scaling");
}

/** @brief Check inspector reset invariants without requiring a graphics device. */
void TestPoseReset() {
    using Target  = TransformReset::Target;
    using Triplet = std::array<float, 3>;
    constexpr Triplet unit{1, 1, 1};
    SavedTransform    original{
        0, {  12,   -5, 4},
         {.25f, -.3f, 0},
         {   2,    1, 3}
    };
    glm::mat4 shear{1}, basis{1};
    shear[1][0]      = .5f;
    basis[3][1]      = 8;
    const auto child = shear * basis;
    original.child_.emplace();
    std::copy_n(glm::value_ptr(shear), 16, original.residual_.data());
    std::copy_n(glm::value_ptr(child), 16, original.child_->data());
    auto pose = original;
    Require(
        ResetPose(pose, Target::ROTATION, {}) && pose.rotation_ == Triplet{} &&
            pose.position_ == original.position_ && pose.scale_ == original.scale_ &&
            pose.child_ == original.child_,
        "Rotation reset changed another channel");
    pose = original;
    Require(
        ResetPose(pose, Target::POSITION, {}) && pose.position_ == Triplet{} &&
            pose.scale_ == original.scale_ && pose.rotation_ == original.rotation_,
        "Position reset lost the authored basis");
    pose = original;
    Require(
        ResetPose(pose, Target::SCALE, {}) && pose.scale_ == unit &&
            pose.position_ == original.position_ && pose.rotation_ == original.rotation_ &&
            glm::make_mat4(pose.child_->data()) == basis &&
            glm::make_mat4(pose.residual_.data()) == glm::mat4{1},
        "Scale reset retained shear or lost the importer transform");
    pose        = original;
    auto second = original;
    second.position_[0] += 10;
    const glm::vec3 center{17, -5, 4};
    Require(
        ResetPose(pose, Target::ALL, center) && ResetPose(second, Target::ALL, center) &&
            pose.position_ == Triplet{-5, 0, 0} && second.position_ == Triplet{5, 0, 0} &&
            pose.rotation_ == Triplet{} && pose.scale_ == unit,
        "Resetting an assembly collapsed its members onto each other");
    Require(ResetPose(pose, Target::ALL, {}), "Root reset failed");
    const auto identity = pose;
    Require(
        ResetPose(pose, Target::ALL, {}) && identity == pose && pose.position_ == Triplet{} &&
            CenterOffset(-.00001f) == 0.f && CenterOffset(.001f) == .001f,
        "A repeated reset produced phantom history");
}

/**
 * @brief Check isolation, per-window selection and visibility across atomic history steps.
 */
void TestObjectVisibility() {
    Require(
        OutputStem("支架.v3.SR3D") == "支架.v3" && OutputStem("gear/1.5") == "gear-1.5" &&
            OutputStem("Cloud Dragon.3mf") == "Cloud Dragon" &&
            OutputName(u8"支架.v3", "3mf") == std::filesystem::path(u8"支架.v3.3mf") &&
            OutputName("part.v2.STL", "obj") == "part.v2.obj" &&
            OutputName("prototype.", "stl") == "prototype.stl" &&
            OutputName("case.1.25", "stl") == "case.1.25.stl",
        "Export name lost version or repeated a format suffix");
    AioModel model;
    AioModel other;
    other.Apply(Command::VISIBILITY, 0);
    Require(!other.Get().CanExport(), "Export remained enabled with no visible rows");
    other.Apply(Command::OBJECT_REVEAL, 0);
    Require(other.Get().CanExport(), "Revealed model was not exportable");
    for (int i = 0; i != 4; ++i) {
        model.Apply(Command::ADD, i);
    }
    model.Apply(Command::VISIBILITY, 2);
    model.Apply(Command::LOCKED, 3);
    model.Apply(Command::OBJECT_ALL, 0);
    const auto& state = model.Get();
    Require(
        state.selected_objects_ == std::set<int>{0, 1, 4} && state.active_ == 4,
        "Select all crossed a hidden or locked root");
    model.Apply(Command::OBJECT_ALL, 0);
    Require(state.selected_objects_.size() == 3, "Select-all shortcut toggled on repeat");
    model.Apply(Command::PICK_OBJECT, 1);
    model.Apply(Command::OBJECT_INVERT, 0);
    Require(
        state.selected_objects_ == std::set<int>{0, 4} && state.active_ == 0,
        "Invert lost active object or included an invisible root");
    const auto normal = state;
    model.Apply(Command::OBJECT_SOLO, 0);
    const auto local = state;
    Require(
        local.ObjectSolo() && !local.Visible(1) && local.Visible(4) &&
            local.objects_ == normal.objects_ && !other.Get().ObjectSolo(),
        "Isolation edited saved visibility or leaked across windows");
    Require(!model.Select({{1}, false}), "Picked a root outside the isolation set");
    model.Apply(Command::PART, 3);
    model.Apply(Command::VISIBILITY, 1);
    Require(state == local, "Excluded scene row changed selection or visibility");
    model.Apply(Command::DESELECT_ALL, 0);
    Require(
        state.ObjectSolo() && state.Visible(0) && state.Visible(4),
        "Clearing the selection discarded isolation");
    model.Apply(Command::OBJECT_ALL, 0);
    Require(state == local, "Select all included roots outside the current view");
    model.Apply(Command::OBJECT_SOLO, 0);
    Require(
        state == normal && !state.Visible(2) && state.Visible(3),
        "Exit isolation disturbed original visibility");
    model.Apply(Command::OBJECT_SOLO, 0);
    model.Apply(Command::OBJECT_HIDE, 0);
    const auto hidden = state;
    Require(
        !hidden.ObjectSolo() && hidden.selected_objects_.empty() && hidden.Visible(1) &&
            !hidden.Visible(0) && !hidden.Visible(4),
        "Hiding all local roots trapped the view");
    const DocumentItem change(local, hidden, {});
    Require(
        change.Restore(hidden, false) == local && change.Restore(local, true) == hidden,
        "Batch visibility was not reversible");
    model.Apply(Command::OBJECT_REVEAL, 0);
    Require(state.Visible(2) && !state.Movable(3), "Show all changed locks");
    model.Restore(local);
    model.Apply(Command::PICK_OBJECT, 0);
    model.Apply(Command::DELETE_SELECTED, 0);
    Require(
        state.ObjectSolo() && !state.Visible(0) && state.Visible(3) &&
            state.solo_objects_.size() == state.objects_.size(),
        "Delete failed to remap the isolation set");
    model.Apply(Command::ADD, 0);
    Require(!state.ObjectSolo() && state.Visible(state.active_), "Insertion became invisible");
    model.Restore(local);
    model.Apply(Command::IMPORT_MENU, 0);
    Require(state.menu_ == Menu::IMPORT_SOURCE && !state.importing_,
            "Clicking Import must wait for the source type");
    model.Apply(Command::DISMISS, 0);
    model.BeginImport();
    model.EndImport({.reference_failed_ = true});
    Require(state.file_status_ == "@imageError" && state.objects_ == local.objects_ &&
                state.selected_objects_ == local.selected_objects_,
            "Unreadable reference changed the scene");
    model.BeginImport();
    model.EndImport({});
    Require(state.ObjectSolo(), "A failed import lost isolation");
    model.Apply(Command::PICK_OBJECT, 4);
    model.Apply(Command::MODE, static_cast<int>(Mode::EDIT));
    Require(
        state.mode_ == Mode::EDIT && state.solo_objects_.empty(),
        "Edit mode inherited an object visibility mask");
}

/**
 * @brief Verify ordered marquee toggles, snapshots and a large single-step undo.
 */
void TestBulkSelection() {
    constexpr int kCount = 8192;
    AioModel      model;
    State         scene = model.Get();
    scene.objects_.clear();
    scene.selected_objects_.clear();
    ObjectSelection even, middle;
    middle.toggle_ = true;
    for (int i = 0; i < kCount; ++i) {
        scene.objects_.push_back(SceneObject{});
        if (i % 2 == 0) {
            even.hits_.push_back(i);
        }
        if (i >= 2048 && i < 6144) {
            middle.hits_.push_back(i);
        }
    }
    model.Restore(std::move(scene));
    Require(model.Select(even), "Bulk replacement did not reach the document");
    const auto before = model.Get();
    Require(
        before.active_ == kCount - 2 && before.selected_objects_.size() == kCount / 2,
        "Wrong lead object after rectangle");
    Require(model.Select(middle), "Large Shift rectangle ignored");
    const auto after = model.Get();
    Require(
        after.active_ == 6143 && after.selected_objects_.size() == kCount / 2,
        "Wrong lead after Shift rectangle");
    for (int i = 0; i < kCount; ++i) {
        const bool prior = i % 2 == 0;
        Require(
            before.selected_objects_.contains(i) == prior &&
                after.selected_objects_.contains(i) == (prior != (i >= 2048 && i < 6144)),
            "Shared selection snapshot modified");
    }
    const DocumentItem item(before, after, {});
    const auto         restored = item.Restore(after, false);
    Require(restored == before && item.Restore(restored, true) == after, "Bulk undo and redo");
    auto detached = before.selected_objects_;
    detached.erase(0);
    detached.insert(1);
    Require(
        before.selected_objects_.contains(0) && !before.selected_objects_.contains(1),
        "Selection write leaked through shared ownership");
}

/**
 * @brief Clear selection repeatedly without selecting a stale mesh or resetting the view.
 */
void TestDashboardSelection() {
    AioModel model;
    model.Apply(Command::VISIBILITY, 0);
    model.Apply(Command::PICK_OBJECT, 0);
    Require(!model.Get().Single(), "A hidden model accepted a canvas pick");
    model.Apply(Command::VISIBILITY, 0);
    model.Apply(Command::LOCKED, 0);
    model.Apply(Command::PICK_OBJECT, 0);
    Require(!model.Get().Single(), "Locked geometry accepted a pick");
    model.Apply(Command::LOCKED, 0);
    model.Apply(Command::PICK_OBJECT, 0);
    model.Apply(Command::PICK_OBJECT, 0);
    Require(model.Get().Single(), "Repeated picks toggled the active model");
    model.Apply(Command::ADD, 0);
    model.Apply(Command::ADD, 1);
    Require(
        model.Select({
            {0, 1},
            false
    }) &&
            model.Get().selected_objects_ == std::set<int>{0, 1},
        "Rectangle did not replace selection");
    model.Apply(Command::INSPECT, 0);
    Require(model.Get().page_ == Page::OBJECT, "Inspection accepted multiple targets");
    Require(
        model.Select({
            {1, 2},
            true
    }) &&
            model.Get().selected_objects_ == std::set<int>{0, 2},
        "Shift rectangle must toggle each hit");
    Require(
        model.Select({{2}, true}) && model.Get().Single() && model.Get().active_ == 0,
        "Active item did not follow Shift click");
    const ObjectSelection shiftMiss{{}, true};
    const ObjectSelection miss{};
    Require(
        !shiftMiss.ShouldPublish(true) && !model.Select(shiftMiss) && model.Get().Single(),
        "Shift miss changed selection");
    Require(
        miss.ShouldPublish(true) && model.Select(miss) && model.Get().selected_objects_.empty(),
        "Blank click or empty box failed to clear selection");
    Require(!miss.ShouldPublish(false) && !model.Select(miss), "Repeated miss created an edit");
    Require(
        model.Select({
            {0, 2},
            false
    }) &&
            model.Select(miss) && model.Get().selected_objects_.empty(),
        "Blank click left part of the group selected");
    for (const auto mode : {Mode::OBJECT, Mode::EDIT, Mode::SCULPT, Mode::RENDER}) {
        model.Apply(Command::MODE, static_cast<int>(mode));
        model.Apply(Command::PROJECTION, 0);
        model.Apply(Command::DESELECT_ALL, 0);
        model.Apply(Command::DESELECT_ALL, 0);
        const auto& state = model.Get();
        const bool retain = mode == Mode::EDIT || mode == Mode::SCULPT;
        Require(
            state.mode_ == mode && !state.perspective_ &&
                (retain ? state.Single() && state.selected_objects_.contains(0)
                        : state.selected_objects_.empty()),
            "Clearing selection changed workspace or detached the edit subject");
        model.Apply(Command::PART, 0);
        Require(state.Single(), "Cannot reselect a scene element");
    }
}

/** @brief Verify sparse edits and history at the target outliner scale. */
void TestLargeScene() {
    State base;
    base.objects_.resize(100000);
    base.scene_                       = SceneOutline::Flat(100000, 0);
    const auto& source                = std::as_const(base);
    State       edited                = source;
    edited.objects_[72120].hidden_    = true;
    edited.scene_.rows_[72120].alias_ = "Wingtip";
    const auto& snapshot              = std::as_const(edited);
    Require(
        &source.objects_[0] == &snapshot.objects_[0] &&
            &source.scene_.rows_[0] == &snapshot.scene_.rows_[0] &&
            !source.objects_[72120].hidden_ && source.scene_.rows_[72120].alias_.empty(),
        "Sparse change copied unaffected pages or modified an older snapshot");
    const auto last  = source.scene_.Id(SceneKind::OBJECT, 0);
    const auto first = source.scene_.Id(SceneKind::OBJECT, 99999);
    Require(
        edited.scene_.Move({last}, first, SceneDrop::BEFORE) && edited.scene_.Find(last) == 0 &&
            source.scene_.Find(last) == 99999 && edited.scene_.Valid(100000, 0),
        "Long range move");
    const DocumentItem history(base, edited, {});
    Require(
        history.Restore(edited, false) == base && history.Restore(base, true) == edited,
        "Large scene replay");
}

/** @brief Move overlapping roots atomically, preserving renderer identity and row order. */
void TestSceneHierarchy() {
    auto       tree  = SceneOutline::Flat(4, 2);
    const auto group = tree.Insert(SceneKind::FOLDER, -1, 0, "Assembly");
    const auto child = tree.Insert(SceneKind::FOLDER, -1, group, "Fasteners");
    const auto a     = tree.Id(SceneKind::OBJECT, 0);
    const auto b     = tree.Id(SceneKind::OBJECT, 2);
    const auto c     = tree.Id(SceneKind::OBJECT, 3);
    const auto light = tree.Id(SceneKind::LIGHT, 0);
    Require(
        tree.Move({a, b}, child, SceneDrop::INSIDE) && tree.Find(b) + 1 == tree.Find(a),
        "Group reordering lost the visual order");
    Require(
        tree.Move({light}, b, SceneDrop::BEFORE) && tree.Valid(4, 2),
        "Moving a light into a mesh group");
    const auto before = tree;
    Require(
        !tree.Move({group, a}, child, SceneDrop::INSIDE) &&
            !tree.Move({group, 0}, c, SceneDrop::AFTER) && tree == before,
        "A cycle or stale selection changed the hierarchy");
    tree.rows_[tree.Find(group)].expanded_ = false;
    tree.rows_[tree.Find(child)].expanded_ = false;
    Require(
        tree.SameContent(before) && tree.Reveal(a) && tree == before,
        "Reveal should only expand the containing groups");
    Require(
        tree.Move({group, child, a}, c, SceneDrop::AFTER) && tree.Find(group) == tree.Find(c) + 1 &&
            tree.Valid(4, 2),
        "Overlapping selection");
    const auto remove = tree.Descendants({child, a});
    Require(remove.size() == 4, "Subtree counted twice");
    tree.Erase(remove);
    Require(
        tree.Valid(2, 1) && tree.Id(SceneKind::OBJECT, 1) == c &&
            tree.Id(SceneKind::LIGHT, 0) == before.Id(SceneKind::LIGHT, 1),
        "Index compaction");
    tree.rows_[0].depth_ = 1;
    Require(!tree.Valid(2, 1), "Orphaned root accepted");
}

/** @brief Removing non-adjacent roots must round-trip row identity, counts and selection. */
void TestObjectRemoval() {
    AioModel model;
    State    source;
    source.objects_.clear();
    source.vertices_ = source.triangles_ = source.file_bytes_ = 0;
    for (int i = 0; i < 5; ++i) {
        auto& row      = source.objects_.emplace_back();
        row.name_      = "row" + std::to_string(i);
        row.vertices_  = i + 1;
        row.triangles_ = 2 * (i + 1);
        row.bytes_     = 3 * (i + 1);
        source.vertices_ += row.vertices_;
        source.triangles_ += row.triangles_;
        source.file_bytes_ += row.bytes_;
    }
    source.active_              = 2;
    source.selected_objects_    = {0, 2, 4};
    auto blocked                = source;
    blocked.objects_[2].locked_ = true;
    model.Restore(blocked);
    model.Apply(Command::DELETE_SELECTED, 0);
    Require(model.Get().objects_ == blocked.objects_, "Locked selection partially removed");
    for (auto mode : {Mode::EDIT, Mode::SCULPT, Mode::RENDER}) {
        blocked       = source;
        blocked.mode_ = mode;
        Require(!blocked.CanRemoveSelection(), "Unintended object deletion outside object mode");
    }
    model.Restore(source);
    model.Apply(Command::DELETE_SELECTED, 0);
    const auto removed = model.Get();
    Require(
        std::ranges::equal(removed.objects_, std::vector<SceneObject>{source.objects_[1], source.objects_[3]}) &&
            removed.selected_objects_.empty() && removed.vertices_ == 6 &&
            removed.triangles_ == 12 && removed.file_bytes_ == 18,
        "Surviving rows or counts changed");
    auto batch      = std::make_shared<ObjectRemoval>();
    batch->indices_ = source.selected_objects_;
    const DocumentItem record(source, removed, {}, batch);
    const auto         restored = record.Restore(removed, false);
    Require(
        restored == source && record.Restore(restored, true) == removed,
        "Non-contiguous removal replay");
    Require(!model.Get().CanRemoveSelection(), "Empty selection enabled deletion");
    Require(
        model.Select({
            {0, 1},
            false
    }),
        "Select survivors");
    model.Apply(Command::DELETE_SELECTED, 0);
    Require(
        model.Get().objects_.empty() && !model.Get().Single() && !model.Get().CanEdit() &&
            !model.Get().SampleOnly(),
        "Last root was not removed");
    model.Apply(Command::SELECT, 0);
    model.Apply(Command::ADD, 1);
    Require(
        model.Get().Single() && model.Get().active_ == 0 && model.Get().objects_[0].generator_ &&
            !model.Get().SampleRoot(),
        "First new object mistaken for the sample");
}

/**
 * @brief Verify reversible parameter previews and minimal tool rail scrolling.
 */
void TestBrushInteraction() {
    Require(AdjustedBrushValue(72, 76, false) == 110, "Brush radius motion");
    Require(AdjustedBrushValue(35, 80, true) == 63, "Brush strength motion");
    Require(AdjustedBrushValue(72, 0, false) == 72, "Returning to the anchor must be a no-op");
    Require(
        AdjustedBrushValue(72, -999, false) == 1 && AdjustedBrushValue(72, 999, false) == 180,
        "Radius range");
    Require(
        AdjustedBrushValue(35, -999, true) == 0 && AdjustedBrushValue(35, 999, true) == 100,
        "Strength range");
    Require(
        AdjustedBrushValue(35, std::numeric_limits<float>::quiet_NaN(), true) == 35,
        "Invalid pointer input changed strength");
    const auto coarse = BrushTravel(72, 0, 40, false, false);
    const auto fine   = BrushTravel(72, coarse, 40, false, true);
    Require(AdjustedBrushValue(72, fine, false) == 94, "Fine mode rescaled earlier travel");
    for (bool strength : {false, true}) {
        const float high = BrushTravel(35, 0, 10000, strength, false);
        const float low  = BrushTravel(35, 0, -10000, strength, false);
        const auto back  = BrushTravel(35, high, -4, strength, false);
        const auto ahead = BrushTravel(35, low, 4, strength, false);
        Require(AdjustedBrushValue(35, back, strength) < (strength ? 100 : 180), "Upper dead zone");
        Require(AdjustedBrushValue(35, ahead, strength) > (strength ? 0 : 1), "Lower dead zone");
        Require(
            BrushTravel(35, 8, std::numeric_limits<float>::infinity(), strength, false) == 8,
            "Invalid pen motion poisoned later input");
    }
    /*
     * Keyboard edits start a fresh drag segment. Returning to its origin must
     * recover the typed value, including with an initially off-center cursor.
     */
    BrushAdjustment motion;
    motion.Anchor(42, 220.f);
    Require(motion.Move(222, 2, false, false) == 42 && !motion.Moved(), "Typed pen jitter");
    Require(motion.Move(230, 8, false, false) == 47 && motion.Moved(), "Resume typed radius");
    Require(motion.Move(220, -10, false, false) == 42, "Return to typed radius");
    motion.Anchor(35, 200.f);
    Require(motion.Move(240, 40, true, false) == 49, "Resume strength");
    Require(motion.Move(280, 40, true, true) == 50, "Fine strength kept coarse travel");
    motion.Anchor(100, 280.f);
    Require(!motion.Moved() && motion.Move(276, -4, true, false) == 99, "Reverse after nudge");
    for (const auto symbol : {0xff51, 0xf702}) {
        Require(BrushAdjustment::Step(symbol) == -1, "Decrease by one");
    }
    for (const auto symbol : {0xff53, 0xf703}) {
        Require(BrushAdjustment::Step(symbol) == 1, "Increase by one");
    }
    for (const auto symbol : {0xff52, 0xf700}) {
        Require(BrushAdjustment::Step(symbol) == 5, "Increase by five");
    }
    for (const auto symbol : {0xff54, 0xf701}) {
        Require(BrushAdjustment::Step(symbol) == -5, "Decrease by five");
    }
    Require(BrushAdjustment::Step('1') == 0, "Keep numeric input separate");
    const SculptBar narrow(405, 11, true);
    const SculptBar normal(550, 11, true);
    const SculptBar wide(950, 11, true);
    Require(!narrow.pressure_ && !narrow.axes_, "Narrow bar must defer groups to inspector");
    Require(normal.axes_ && normal.pressure_ && !normal.tools_, "Compact symmetry layout");
    Require(wide.tools_ && wide.recent_ && wide.track_ <= 154, "Wide brush layout");
    Require(!SculptBar(950, 45, false).strength_pressure_, "Unsupported pressure switch");
    for (const float height : {44.f, 317.f, 900.f}) {
        float offset = 0;
        for (const int brush : {0, 37, 48, 38, 62, 6, 1}) {
            const float top  = BrushTop(brush);
            const float next = RevealBrush(brush, offset, height);
            Require(
                next >= 0 && next <= top && next + height >= top + kBrushButton + 2 * kBrushGap,
                "Shortcut left a brush off screen");
            Require(RevealBrush(brush, next, height) == next, "Visible brush moved the rail");
            offset = next;
        }
    }
    static_assert(BrushSlot(11) == 0 && BrushSlot(6) == 6 && BrushSlot(0) == 15);
    static_assert(BrushSlot(37) == 35 && BrushSlot(39) == 37 && BrushSlot(62) == 62);
    for (size_t i = 0; i < kBrushOrder.size(); ++i) {
        Require(BrushSlot(kBrushOrder[i]) == int(i), "Brush highlight no longer follows the icon");
    }
    for (const int slot : kGroupStarts) {
        Require(
            BrushTop(slot) - BrushTop(slot - 1) == kBrushButton + 3 * kBrushGap,
            "Group separator and highlight disagree");
    }
    Require(RevealBrush(6, 95, 315) == 95, "Visible tool reset manual scrolling");
}

/**
 * @brief Keep selections, object locks and numeric validation independent across scene roots.
 */
/** @brief A document controls X-ray independently of the lens and other windows. */
void TestXraySelection() {
    AioModel editor;
    AioModel other;
    editor.Apply(Command::MESH_XRAY, 0);
    Require(!editor.Get().pick_through_, "X-ray must stay in edit mode");
    editor.Apply(Command::MODE, static_cast<int>(Mode::EDIT));
    editor.Apply(Command::MESH_XRAY, 0);
    editor.Apply(Command::PROJECTION, 0);
    Require(
        editor.Get().pick_through_ && !editor.Get().perspective_ && !other.Get().pick_through_,
        "X-ray leaked between lenses or documents");
    editor.Apply(Command::MESH_XRAY, 0);
    Require(!editor.Get().pick_through_, "Failed to restore solid picking");
    editor.Apply(Command::FACE, 0);
    editor.Apply(Command::MESH_HANDLE, static_cast<int>(MeshHandle::LOOP_CUT));
    Require(
        editor.Get().handle_tool_ == MeshHandle::LOOP_CUT && editor.Get().selection_ == 1,
        "Loop shortcut should enter the edge tool without a selection");
    editor.Apply(Command::MESH_SEGMENTS, 32);
    Require(editor.Get().bevel_segments_ == 16, "Cut maximum");
    editor.Apply(Command::MESH_SEGMENTS, -40);
    Require(editor.Get().bevel_segments_ == 1, "Cut minimum");
    editor.Apply(Command::MESH_HANDLE, 0);
    Require(editor.Get().handle_tool_ == MeshHandle::NONE, "Loop escape");
}

/**
 * @brief Keep shared sculpt controls independent of tool resets and window boundaries.
 */
void TestSculptWorkflow() {
    AioModel editor;
    editor.Apply(Command::MODE, int(Mode::SCULPT));
    Require(editor.Get().mode_ == Mode::SCULPT, "Enter sculpt");
    Require(!editor.Get().mask_through_, "A new mask should stop at the visible surface");
    Require(editor.Get().PreviousBrush() == -1, "New document has no previous tool");

    editor.Apply(Command::BRUSH_RADIUS, 48);
    editor.Apply(Command::BRUSH, 9);
    editor.Apply(Command::BRUSH, 10);
    editor.Apply(Command::BRUSH, 3);
    editor.Apply(Command::BRUSH, 3);
    editor.Apply(Command::BRUSH, -1);
    editor.Apply(Command::BRUSH, int(kBrushes.size()));
    Require(
        editor.Get().recent_brushes_ == std::array{10, 9, 6} && editor.Get().brush_ == 3,
        "Recent tools must be distinct and ordered by use");
    editor.Apply(Command::BRUSH, editor.Get().PreviousBrush());
    Require(
        editor.Get().brush_ == 10 && editor.Get().PreviousBrush() == 3,
        "B did not swap the active and previous brush");
    editor.Apply(Command::BRUSH, 6);
    Require(
        editor.Get().radius_ == 48 && editor.Get().recent_brushes_ == std::array{10, 3, 9},
        "Recall lost the configured radius");
    auto held = editor.Get();
    held.TemporarySmooth();
    Require(
        held.brush_ == 0 && held.recent_brushes_ == editor.Get().recent_brushes_,
        "Holding Shift moved the palette");
    editor.Apply(Command::TOGGLE_MASK, 0);
    editor.Apply(Command::BRUSH_STRENGTH, 0);
    editor.Apply(Command::MASK_SHAPE, 2);
    editor.Apply(Command::MASK_THROUGH, 1);
    editor.Apply(Command::TOGGLE_MASK, 0);
    Require(
        editor.Get().brush_ == 6 && editor.Get().strength_ == 0 &&
            editor.Get().recent_brushes_ == held.recent_brushes_,
        "Mask round trip displaced a working brush");

    editor.Apply(Command::BRUSH, 10);
    editor.Apply(Command::BRUSH_RADIUS, 95);
    editor.Apply(Command::STRENGTH, 3);
    editor.Apply(Command::STABILIZER, 11);
    editor.Apply(Command::SYMMETRY, 1);
    editor.Apply(Command::SCULPT_MATCAP, 3);
    const auto configured = editor.Get();
    editor.Apply(Command::RESET_BRUSH, 6);
    Require(editor.Get() == configured, "Stale reset changed a different brush");
    editor.Apply(Command::RESET_BRUSH, 10);
    const auto& state = editor.Get();
    Require(
        state.CurrentProfile() == kBrushDefaults[10] && state.radius_ == 95 &&
            state.strength_ == 15,
        "Reset changed shared radius or strength");
    Require(
        state.symmetry_ == 2 && state.matcap_ == 3 && state.mask_shape_ == 2 && state.mask_through_,
        "Brush reset cleared shared preferences");
    editor.Restore(configured);
    Require(
        editor.Get().CurrentProfile() == configured.CurrentProfile(),
        "Restore lost brush settings");
    const AioModel other;
    Require(
        other.Get().PreviousBrush() < 0 && !other.Get().mask_through_ &&
            other.Get().radius_ == 72 && other.Get().strength_ == 50,
        "Brush choices leaked across windows");
}

/**
 * @brief Keep a temporary inspection cursor bounded without modifying the document.
 */
void TestFindingNavigation() {
    using Bounds = std::array<std::array<float, 3>, 2>;
    const Bounds part{{{-32, -32, 0}, {32, 32, 50}}};
    const Bounds hole{{{-32, -32, 50}, {32, 32, 50}}};
    const Bounds point{hole[0], hole[0]};
    const auto   frame = InspectionFrame(hole, part);
    const auto   local = InspectionFrame(point, part);
    Require(frame[0][0] < -32 && frame[1][0] > 32 && frame[1][0] < 35,
            "A large opening consumed too little of the viewport");
    Require(local[0][2] < 50 && local[1][2] > 50 && InspectionFrame(point, {}) == point,
            "A vertex lost its surrounding geometry or the camera point fallback");
    for (bool perspective : {false, true}) {
        const auto view = FittedPose({}, frame, 656, 500, 1, perspective);
        const auto base = FittedPose({}, hole, 656, 500, 1, perspective);
        Require(view.target_ == base.target_ && view.radius_ <= 1.25f * base.radius_,
                "Inspection frame zoomed too far out");
    }

    AioModel editor;
    auto state = editor.Get();
    auto report = std::make_shared<Inspection>();
    auto     sites  = std::make_shared<InspectionSites>();
    (*sites)[0].resize(2);
    (*sites)[1].resize(3);
    report->sites_   = std::move(sites);
    report->partial_ = true;
    state.report_    = std::move(report);
    editor.Restore(state);
    editor.Apply(Command::REPAIR_OPEN, 0);
    Require(editor.Get().RepairActive() && editor.Get().keep_repair_source_,
            "Repair is not isolated or preserving the source by default");
    editor.Apply(Command::AUDIT_FOCUS, 1);
    editor.Apply(Command::REPAIR_EXIT, 0);
    Require(!editor.Get().RepairActive() && editor.Get().Findings().empty() &&
                editor.Get().report_ == state.report_,
            "Leaving repair must drop the locator, not the source report");
    auto blocked = state;
    blocked.selected_objects_.clear();
    editor.Restore(blocked);
    editor.Apply(Command::REPAIR_OPEN, 0);
    Require(!editor.Get().RepairActive(), "Entered repair without a selection");
    blocked.selected_objects_ = {0, 1};
    editor.Restore(blocked);
    editor.Apply(Command::REPAIR_OPEN, 0);
    Require(!editor.Get().RepairActive(), "Entered repair with multiple objects");
    editor.Restore(state);
    editor.Apply(Command::AUDIT_FOCUS, 2);
    Require(editor.Get().Findings().empty(), "Located an empty category");
    editor.Apply(Command::AUDIT_FOCUS, 1);
    editor.Apply(Command::AUDIT_STEP, -1);
    Require(editor.Get().finding_index_ == 2, "Previous did not wrap");
    editor.Apply(Command::AUDIT_STEP, 1);
    Require(editor.Get().finding_index_ == 0, "Next did not wrap");
    editor.Apply(Command::AUDIT_STEP, 1);
    editor.Apply(Command::AUDIT_FOCUS, 0);
    Require(
        editor.Get().finding_index_ == 0 && editor.Get().Findings().size() == 2,
        "A category inherited another row's index");
    editor.Apply(Command::AUDIT_FOCUS, -1);
    Require(editor.Get() == state, "Temporary navigation edited a document");
    editor.Apply(Command::AUDIT_FOCUS, 0);
    auto reset = editor.Get();
    reset.ClearReview();
    Require(reset.Findings().empty() && reset.finding_row_ == -1, "Stale locator after review");
    editor.Restore(state);
    editor.Apply(Command::REPAIR_OPEN, 0);
    editor.Apply(Command::REPAIR_SCOPE, 1);
    using Scope = RepairPlan::Scope;
    Require(
        editor.Get().repair_plan_.scope_ == Scope::ALL, "Partial report accepted scoped repair");
    auto scoped   = state;
    auto openings = std::make_shared<InspectionSites>();
    (*openings)[1].resize(2);
    (*openings)[1][0].diameter_ = 3.;
    (*openings)[1][1].diameter_ = .95;
    auto measured               = std::make_shared<Inspection>();
    measured->complete_         = true;
    measured->sites_            = openings;
    measured->openings_         = 2;
    measured->open_             = 8;
    scoped.report_              = measured;
    editor.Restore(scoped);
    editor.Apply(Command::REPAIR_OPEN, 0);
    editor.Apply(Command::REPAIR_SCOPE, 1);
    Require(
        editor.Get().ActiveOpening() == 0 && editor.Get().PatchCount() == 1, "No default opening");
    editor.Apply(Command::AUDIT_STEP, 1);
    Require(
        editor.Get().ActiveOpening() == 1 && editor.Get().PatchCount() == 1,
        "Wrong active opening");
    editor.Apply(Command::AUDIT_FOCUS, -1);
    Require(!editor.Get().PatchCount(), "Closing the locator authorized an unintended repair");
    editor.Apply(Command::REPAIR_SCOPE, 2);
    Require(editor.Get().repair_plan_.limit_ == 95 && editor.Get().PatchCount() == 1,
            "Size control did not start at the smallest opening");
    Require(RepairPlan::Threshold(16.0000032) == 1600 &&
                RepairPlan::Threshold(16.001) == 1601 && RepairPlan::Threshold(.009) == 1,
            "Tolerance changed physical opening selection");
    editor.Apply(Command::AUDIT_FOCUS, 1);
    Require(editor.Get().ActiveOpening() == 1, "Locator started on a hole outside the size limit");
    editor.Apply(Command::REPAIR_LIMIT, 94);
    Require(!editor.Get().PatchCount(), "Rounded an opening into range");
    editor.Apply(Command::REPAIR_LIMIT, 95);
    Require(editor.Get().PatchCount() == 1, "Missed an opening exactly at the limit");
    editor.Apply(Command::REPAIR_EXIT, 0);
    Require(editor.Get().repair_plan_ == RepairPlan{}, "Repair scope leaked into the next session");
    state.objects_[state.active_].locked_ = true;
    editor.Restore(state);
    editor.Apply(Command::REPAIR_OPEN, 0);
    Require(!editor.Get().RepairActive(), "Entered repair with a locked object");
    editor.Apply(Command::AUDIT_FOCUS, 1);
    Require(editor.Get().finding_row_ == -1, "Followed an unavailable selection");
}

/** @brief The post-sculpt report can return to a protected layer without erasing it. */
void TestSculptReport() {
    AioModel editor;
    editor.Apply(Command::BRUSH, 9);
    editor.Apply(Command::REVIEW_SCULPT_LAYER, 37);
    Require(editor.Get().mode_ == Mode::OBJECT, "No report to resolve");
    auto state = editor.Get();
    editor.Apply(Command::REVIEW_VOXEL, 0);
    Require(editor.Get().mode_ == Mode::OBJECT, "Opened reconstruction without a report");
    auto damaged       = state;
    damaged.report_    = std::make_shared<Inspection>(Inspection{.topology_ = 3, .partial_ = true});
    editor.Restore(damaged);
    editor.Apply(Command::REVIEW_VOXEL, 0);
    Require(
        editor.Get().SculptSurface() && editor.Get().objects_ == damaged.objects_ &&
            !editor.Get().remesh_ && !editor.Get().preview_,
        "Review should reveal the panel without starting a reconstruction");
    state.report_        = std::make_shared<Inspection>(Inspection{true, false, 3, 0, 0});
    state.sculpt_review_ = true;
    for (int brush : {37, 38, 48}) {
        editor.Restore(state);
        editor.Apply(Command::REVIEW_SCULPT_LAYER, brush);
        Require(
            editor.Get().SculptSurface() && editor.Get().brush_ == brush &&
                editor.Get().objects_ == state.objects_,
            "Opening a layer changed the mesh or selected the wrong brush");
        if (brush == 37) {
            editor.Apply(Command::MASK_SHAPE, 1);
            Require(
                editor.Get().StrokeLabel() == "@maskAdd" &&
                    editor.Get().StrokeLabel(true) == "@brush0",
                "Shift left a stale mask label");
            editor.Apply(Command::TOGGLE_MASK, 0);
            Require(editor.Get().brush_ == 9, "Return from mask lost the active preset");
        }
    }
    state.ClearReview();
    Require(!state.sculpt_review_ && !state.report_, "Stale report remained pinned");
}

void TestObjectEditing() {
    AioModel editor;
    Require(editor.Get().strength_ == 50 && editor.Get().spacing_ == 20, "Draw defaults");
    editor.Apply(Command::BRUSH, 9);
    editor.Apply(Command::TOGGLE_MASK, 0);
    Require(editor.Get().brush_ == 37, "Mask shortcut");
    editor.Apply(Command::MASK_SHAPE, 3);
    editor.Apply(Command::SCULPT_MATCAP, 4);
    editor.Apply(Command::SCULPT_MATCAP, 6);
    editor.Apply(Command::MASK_SHAPE, -1);
    editor.Apply(Command::TOGGLE_MASK, 0);
    Require(
        editor.Get().brush_ == 9 && editor.Get().matcap_ == 4 && editor.Get().mask_shape_ == 3,
        "Restore the previous brush, reject invalid preferences");
    AioModel other;
    Require(
        other.Get().matcap_ == 0 && other.Get().mask_shape_ == 0,
        "Independent document preferences");
    Require(editor.Get().pressure_radius_ && editor.Get().spacing_ == 12, "Clay Thumb defaults");
    editor.Apply(Command::BRUSH, 6);
    editor.Apply(Command::RADIUS, 1);
    editor.Apply(Command::STABILIZER, 23);
    editor.Apply(Command::PRESSURE_RADIUS, 0);
    editor.Apply(Command::BRUSH_DENSITY, 12);
    editor.Apply(Command::PAINT_COLOR, 0x123456);
    editor.Apply(Command::PAINT_RED, 999);
    editor.Apply(Command::PAINT_GREEN, -10);
    editor.Apply(Command::PAINT_BLUE, 110);
    Require(editor.Get().paint_color_ == 0xff006e, "RGB editing did not clamp per component");
    editor.Apply(Command::SYMMETRY, 0);
    editor.Apply(Command::SYMMETRY, 2);
    Require(editor.Get().symmetry_ == 5, "Multi-axis mirror selection");
    editor.Apply(Command::SYMMETRY, 0);
    editor.Apply(Command::SYMMETRY, 2);
    const int initial = editor.Get().radius_;
    for (int i = 0; i < 10; ++i) {
        auto temporary = editor.Get();
        temporary.TemporarySmooth();
        Require(
            temporary.brush_ == 0 && temporary.strength_ == 50 && temporary.spacing_ == 10 &&
                editor.Get().brush_ == 6 && temporary.radius_ == initial &&
                temporary.stabilizer_ == 23,
            "Shift changed persistent brush");
        editor.Apply(Command::BRUSH, 3);
        Require(
            editor.Get().stabilizer_ == 0 && !editor.Get().pressure_radius_ &&
                editor.Get().density_ == 25,
            "Per-brush controls leaked");
        Require(editor.Get().radius_ == initial, "Grab replaced the shared brush radius");
        editor.Apply(Command::BRUSH, 6);
        Require(
            editor.Get().stabilizer_ == 23 && editor.Get().pressure_radius_ &&
                editor.Get().density_ == 12,
            "Per-brush controls not restored");
        Require(editor.Get().radius_ == initial, "Brush settings not restored");
    }

    using Property = TransformEdit::Property;
    Require(ParseTransform(Property::ROTATION, "-45.25") == -45.25f, "Signed angles");
    Require(ParseTransform(Property::POSITION, "+0.5") == .5f, "Signed coordinates");
    for (const auto text : {"", "+-2", "1x", "-", "nan", "inf", "0", "-1"}) {
        Require(!ParseTransform(Property::SIZE, text), "Invalid dimension");
        Require(!ParseTransform(Property::SCALE, text), "Invalid scale");
    }
    Require(TransformStep(Property::POSITION, true) == .025f, "Fine drag");
    AioModel model;
    model.Apply(Command::ADD, 0);
    model.Apply(Command::ADD, 5);
    const auto& state = model.Get();
    Require(state.active_ == 2 && state.objects_.size() == 3 && state.Single(), "Appending meshes");
    model.Apply(Command::LOCKED, 1);
    model.Apply(Command::PICK_OBJECT, 1);
    Require(state.active_ == 2 && !state.objects_[2].locked_, "Locked sibling");
    model.Apply(Command::PICK_OBJECT, 0);
    model.Apply(Command::VISIBILITY, 2);
    Require(
        state.active_ == 0 && state.Single() && state.objects_[2].hidden_, "Sibling visibility");
    model.BeginImport();
    model.EndImport({});
    Require(
        state.objects_.size() == 3 && state.import_failed_ && !state.importing_, "Failed import");
}

/**
 * @brief Keep hand motion aligned to the viewport even when orbiting past a pole.
 */
void TestHandPan() {
    XOS::Common::RunLoop loop(16);
    auto                 events = std::make_shared<WindowEvents>(loop.GetTaskRunner());
    SphericalCamera      camera(events);
    for (const float polar : {0.f, 60.f, 90.f, 180.f, -125.f}) {
        camera.Orient(-35, polar);
        camera.SetZoom(.7f);
        const auto start = camera.Get();
        const auto basis = BasisFor(start);
        camera.Begin();
        camera.Drag(start, .04f, .1f, {800, 600});
        camera.Drag(start, .15f, -.1f, {800, 600});
        camera.Finish();
        const auto& end          = camera.Get();
        const auto  displacement = [&](const auto& axis) {
            float delta = 0;
            for (int i = 0; i < 3; ++i) {
                delta += (end.target_[i] - start.target_[i]) * axis[i];
            }
            return delta;
        };
        Require(
            std::abs(displacement(basis.right_) + 120) < .001f &&
                std::abs(displacement(basis.up_) + 60) < .001f &&
                std::abs(displacement(basis.eye_)) < .001f,
            "Pan direction or depth");
        Require(
            end.heading_ == start.heading_ && end.polar_ == start.polar_ &&
                end.radius_ == start.radius_,
            "Hand motion changed orientation or zoom");
        Require(camera.Restore(false) && camera.Get() == start, "Pan undo");
    }
}

/**
 * @brief Verify press-relative rotation, pole crossings and world-space pan.
 */
void TestSphericalCamera() {
    XOS::Common::RunLoop loop(16);
    auto                 events = std::make_shared<WindowEvents>(loop.GetTaskRunner());
    SphericalCamera      camera(events);
    const auto           start = camera.Get();
    const auto           eye   = SphericalCamera::Position(start, 10);
    Require(
        start.target_ == std::array<float, 3>{} && std::abs(eye[0] - 7.5f) < .0001f &&
            std::abs(eye[2] - 5.f) < .0001f,
        "Initial world view");
    camera.Begin();
    camera.Drag(start, .125f, .25f);
    camera.Drag(start, .125f, .25f);
    Require(camera.Get() == OrbitPose{15, 15, 1}, "Drag drift or direction");
    camera.Drag(start, .75f, -1.f);
    Require(camera.Get() == OrbitPose{150, -120, 1}, "Continuous turn");
    camera.Finish();
    Require(
        camera.Restore(false) && camera.Get() == start && !camera.Restore(false),
        "Single gesture undo");
    camera.Drag(start, .25f, -.25f, {400, 200});
    auto        pan    = camera.Get();
    const auto& center = pan.target_;
    const float depth  = center[0] * eye[0] + center[1] * eye[1] + center[2] * eye[2];
    Require(
        std::abs(depth) < .001f &&
            std::abs(std::hypot(center[0], center[1], center[2]) - std::hypot(100.f, 50.f)) < .001f,
        "Pan plane");
    pan.roll_ = 30;
    Require(CameraChanged(pan).Read() == pan, "Roll and target delivery");
    camera.SetZoom(.2f);
    Require(
        camera.Get().target_ == center && AxisView(camera.Get(), 3).target_ == center,
        "Preserve pan across zoom and snap");
    camera.Orient(750, -800);
    Require(camera.Get().heading_ == 30 && camera.Get().polar_ == -80, "Free rotation");
    camera.Reset();
    Require(camera.Get() == start, "Reset to origin");
}

/** @brief Cover small parts, widely separated meshes and clearance around the floating dock. */
void TestFrameRange() {
    float previous = -1;
    for (int i = 0; i <= 1000; ++i) {
        const float fraction = i / 1000.f;
        const float thumb    = ZoomThumb(fraction);
        Require(
            thumb > previous && std::abs(ZoomFromThumb(thumb) - fraction) < 1.e-6f,
            "Precision slider drift");
        previous = thumb;
    }
    Require(ZoomThumb(.5f) == .5f && ZoomFromThumb(.5f) == .5f, "Default zoom moved");
    const OrbitPose from{
        0, 0, 1, {0, 0, 0},
           0
    };
    const std::array ray{
        std::array{0.f, 0.f, -20000.f},
        std::array{0.f, 0.f,  20000.f}
    };
    const auto pole = FittedPose(from, ray, 900, 720, 1, true);
    Require(pole.radius_ * (kEyeDistance - kNearPlane) > 20000.f, "Clipped end-on edge");
    for (const float polar : {0.f, 180.f}) {
        const auto edge = FittedPose({0, polar}, ray, 900, 720, 1, false);
        Require(edge.radius_ == .125f, "End-on orthographic focus lost the surrounding mesh");
    }
    for (float span : {.5f, 10.f, 500.f, 1000000.f}) {
        const std::array box{
            std::array{    span, -span,  0.f},
            std::array{2 * span,   0.f, span}
        };
        for (bool perspective : {false, true}) {
            // Imported parts use a fitted reference scale independent of the scroll limits.
            const float fit     = std::clamp(span / 500.f, .001f, 2000.f);
            const auto  pose    = FittedPose(from, box, 594, 400, fit, perspective);
            const auto  limited = FittedPose(from, box, 594, 400, 1, perspective);
            Require(
                std::abs(limited.radius_ - std::clamp(pose.radius_ * fit, .01f, 1000.f)) < .001f,
                "Frame escaped camera travel");
            Require(
                pose.target_ == std::array{1.5f * span, -.5f * span, .5f * span},
                "Wrong multi-object pivot");
            const float depth = perspective ? .5f * span / kEyeDistance : 0.f;
            const float half  = .5f * span * 400 / (kFrameSpan * (pose.radius_ * fit - depth));
            Require(
                half > 120 &&
                    half + (.5f + kViewDrop) * 400 <= 400 - kCanvasInset - kToolbarHeight - 11.99f,
                "Frame too small or under bottom toolbar");
        }
    }
    const OrbitPose far{
        0, 0, 1, {6000, 0, 0},
           0
    };
    const FrameMotion outbound(from, far, 1);
    const FrameMotion inbound(far, from, 1);
    const auto        middle = outbound.At(outbound.Duration() / 2);
    Require(
        middle == inbound.At(inbound.Duration() / 2) && middle.radius_ > from.radius_,
        "Long pan lost its context");
    const FrameMotion interrupted(middle, pole, 1);
    Require(interrupted.At(0) == middle && interrupted.At(1) == pole, "Interrupted view jumped");
}

/** @brief Keep interactive lighting and the output job independent of the active panel. */
void TestRenderLightSessions() {
    AioModel    model;
    const auto& state = model.Get();
    model.Apply(Command::MODE, int(Mode::RENDER));
    for (int kind = Lamp::POINT; kind <= Lamp::AREA; ++kind) {
        model.Apply(Command::ADD_LIGHT, kind);
        for (auto tier : {RenderTier::HIGH, RenderTier::TRACE, RenderTier::NORMAL}) {
            const bool trace = tier == RenderTier::TRACE;
            model.Apply(trace ? Command::TRACE : Command::RENDER, int(tier));
            Require(
                state.tier_ == tier && state.tab_ == 0 && state.LampSelected() &&
                    state.LightsReady() && state.TraceSurface() == trace,
                "Engine switch lost the light editor or its trace session");
            const int energy = 140 + kind * 10 + int(tier);
            model.Apply(Command::LIGHT_ENERGY, energy);
            model.Apply(Command::LIGHT_HEADING, -60 + kind);
            Require(
                state.lighting_.lamps_[kind].energy_ == energy &&
                    state.lighting_.lamps_[kind].azimuth_ == -60 + kind,
                "Light edits did not reach the active emitter");
            model.Apply(Command::TOOL, int(ViewportTool::MOVE));
            model.Apply(Command::IMAGE, 0);
            Require(
                state.active_light_ == kind && state.tab_ == 0 &&
                    state.tool_ == ViewportTool::MOVE && state.TraceSurface() == trace,
                "Still render changed the lamp or tool");
            model.Apply(Command::CAMERA, 0);
            model.Apply(Command::PICK_LIGHT, kind);
            Require(
                state.tier_ == tier && state.ShowLightGuides() && state.TraceSurface() == trace &&
                    state.LampSelected(),
                "Picking a light disabled the current engine");
        }
    }
    model.Apply(Command::TRACE, 0);
    model.Apply(Command::TRACE, 0);
    Require(state.tab_ == 2 && state.TraceSurface(), "Could not re-open trace settings");
    model.Apply(Command::TRACE_VIEWPORT, 0);
    model.Apply(Command::PICK_LIGHT, 0);
    Require(!state.trace_preview_ && state.TraceSurface(), "Preview toggle disabled stills");

    while (state.lighting_.lamps_.size() < Lighting::kLimit) {
        const auto count = state.lighting_.lamps_.size();
        model.Apply(Command::ADD_LIGHT, Lamp::POINT);
        Require(state.lighting_.lamps_.size() == count + 1, "Lamp creation failed");
    }
    model.Apply(Command::LIGHT_MENU, 0);
    Require(state.menu_ == Menu::LIGHT, "Full lamp list became inaccessible");
    model.Apply(Command::ADD_LIGHT, Lamp::SPOT);
    Require(state.lighting_.lamps_.size() == Lighting::kLimit, "Lamp limit exceeded");
    model.Apply(Command::PICK_LIGHT, 1);
    Require(state.active_light_ == 1 && state.TraceSurface(), "Full rig could not be edited");
}

/**
 * @brief Check rectangular light selection and independent document settings.
 */
void TestLighting() {
    AioModel model;
    AioModel other;
    const auto& state = model.Get();
    Require(state.lighting_.ibl_energy_ == 30 && state.lighting_.energy_ == 10,
            "IBL and ambient light must start at independent energies");
    model.Apply(Command::ADD_LIGHT, Lamp::AREA);
    Require(state.LampSelected() && state.selected_objects_.empty() && state.lighting_.enabled_,
            "Adding a light did not release the mesh selection");
    auto mixed = state;
    mixed.selected_objects_.insert(0);
    Require(!mixed.LampSelected(), "Mixed selection exposed a lamp helper");
    model.Apply(Command::LIGHT_WIDTH, 265);
    model.Apply(Command::LIGHT_HEIGHT, 112);
    model.Apply(Command::LIGHT_ENERGY, 156);
    model.Apply(Command::LIGHT_COLOR, 0xffbf80);
    model.Apply(Command::AMBIENT_COLOR, 0xffeedb);
    const auto& lamp = state.lighting_.lamps_.front();
    Require(lamp.kind_ == Lamp::AREA && lamp.width_ == 265 && lamp.height_ == 112 &&
                lamp.energy_ == 156 && lamp.color_ == 0xffbf80 &&
                state.lighting_.ambient_ == 0xffeedb && !state.lighting_.panorama_,
            "Lamp geometry, tint or environment channels crossed");
    model.Apply(Command::MODE, int(Mode::RENDER));
    Require(state.LampSelected() && state.ShowLightGuides(), "Render lost light selection");
    Require(!model.Select({{}, true}) && !state.CanFinish() &&
                !RailShortcut(state, 'R') && !RailShortcut(state, 'S') &&
                RailShortcut(state, 'G') == ViewportTool::MOVE,
            "Lamp selection exposed mesh-only tools or was lost on Shift miss");
    const auto beforeMove = state;
    model.Apply(Command::LIGHT_DISTANCE, 760);
    const DocumentItem move(beforeMove, state, {});
    const auto         undone = move.Restore(state, false);
    Require(undone == beforeMove && move.Restore(undone, true) == state,
            "Lamp motion did not restore the emitter and its selection");
    model.Apply(Command::LIGHT_CONE, 9);
    Require(state.ShowLightGuides() && lamp.distance_ == 760 && lamp.Reference() == 380 &&
                lamp.angle_ == 35, "Area light accepted a cone or changed its calibration");
    model.Apply(Command::LIGHT_RESET, 0);
    Require(lamp.distance_ == 380 && lamp.kind_ == Lamp::AREA, "Reset changed the light type");
    model.Apply(Command::LIGHT_GUIDES, 0);
    model.Apply(Command::MODE, int(Mode::OBJECT));
    Require(state.LampSelected() && state.ShowLightGuides(), "Workspace guide flags leaked");
    model.Apply(Command::SHOW_LIGHT, 0);
    Require(lamp.hidden_ && model.Select({{}, false}) && !state.LampSelected(),
            "Deselecting a lamp left the inspector active");
    model.Apply(Command::REMOVE_LIGHT, 0);
    Require(state.lighting_.lamps_.empty() && other.Get().lighting_ == Lighting{},
            "Removing a lamp affected another document");
    model.Apply(Command::MODE, int(Mode::RENDER));
    for (int kind = Lamp::POINT; kind <= Lamp::AREA; ++kind) {
        model.Apply(Command::ADD_LIGHT, kind);
        model.Apply(Command::LIGHT_DISTANCE, 530);
        model.Apply(Command::LIGHT_COLOR, 0xffdfb5 - kind);
        model.Apply(Command::LIGHT_ENERGY, 145 + kind);
        model.Apply(Command::LIGHT_CONE, 24);
        model.Apply(Command::LIGHT_WIDTH, 271);
        const auto& current = state.lighting_.lamps_.at(kind);
        Require(current.color_ == 0xffdfb5 - kind && current.energy_ == 145 + kind &&
                    current.distance_ == (kind == Lamp::DIRECTIONAL ? 380 : 530) &&
                    current.angle_ == (kind == Lamp::SPOT ? 24 : 35) &&
                    current.width_ == (kind == Lamp::AREA ? 271 : 180),
                "Render parameter membership mismatch");
        Require(model.Select({{}, false}) && !state.LampSelected(), "Render miss kept lamp");
        model.Apply(Command::LIGHT_GUIDES, 0);
        model.Apply(Command::PICK_LIGHT, kind);
        Require(state.ShowLightGuides() && state.LampSelected() && !state.CanFinish(),
                "Scene tree selection did not restore lamp handles");
        model.Apply(Command::MODE, int(Mode::OBJECT));
        Require(state.active_light_ == kind, "Object workspace lost the render light");
        model.Apply(Command::MODE, int(Mode::RENDER));
    }
    model.Apply(Command::ENVIRONMENT, 0);
    model.Apply(Command::IBL_ROTATION, 90);
    Require(!state.LampSelected() && !state.lighting_.rotation_,
            "Empty environment retained a handle or rotated an absent HDR");
    auto withMap = state;
    withMap.lighting_.panorama_ = std::make_shared<Panorama>();
    model.Restore(std::move(withMap));
    model.Apply(Command::IBL_ROTATION, 90);
    model.Apply(Command::IBL_ENERGY, 58);
    model.Apply(Command::AMBIENT_TOGGLE, 0);
    Require(!state.lighting_.ambient_on_ && state.lighting_.rotation_ == 90 &&
                state.lighting_.ibl_energy_ == 58, "Environment channels crossed");
    const auto shared = state.lighting_;
    model.Apply(Command::MODE, int(Mode::OBJECT));
    Require(state.lighting_ == shared, "Object mode discarded the render environment");
    model.Apply(Command::IBL_ROTATION, 45);
    model.Apply(Command::IBL_ENERGY, 120);
    model.Apply(Command::MODE, int(Mode::RENDER));
    Require(state.lighting_.panorama_ == shared.panorama_ && state.lighting_.rotation_ == 45 &&
                state.lighting_.ibl_energy_ == 120 && !other.Get().lighting_.panorama_,
            "Environment settings were not shared within exactly one document");
    model.Apply(Command::IBL_CLEAR, 0);
    Require(state.lighting_.ambient_ == shared.ambient_ && !state.lighting_.ambient_on_ &&
                state.lighting_.lamps_ == shared.lamps_, "Clearing a map changed the other lights");
    Require(!state.lighting_.panorama_ && !state.lighting_.rotation_ &&
                state.lighting_.ibl_energy_ == Lighting{}.ibl_energy_,
            "Cleared panorama retained old controls");
    model.Apply(Command::PICK_LIGHT, 2);
    model.Apply(Command::REMOVE_LIGHT, 0);
    Require(state.active_light_ == 1 && state.lighting_.lamps_[1].kind_ == Lamp::DIRECTIONAL,
            "Removing a different light moved the inspector");
}

/**
 * @brief Verify off-center zoom, framing under roll, point focus and camera history.
 */
void TestFocusAndZoom() {
    XOS::Common::RunLoop loop(16);
    auto                 events = std::make_shared<WindowEvents>(loop.GetTaskRunner());
    SphericalCamera      camera(events);
    const auto           start  = camera.Get();
    const auto           lens   = BasisFor(start);
    const auto           center = ZoomAnchor(500, 318, 1000, 600, 1);
    Require(std::hypot(center[0], center[1]) < .001f, "Lens and cursor center differ");
    const auto anchor = ZoomAnchor(210, 410, 1000, 600, 1);
    camera.Begin();
    for (float value : {.51f, .64f, .83f, .72f}) {
        camera.SetZoom(value, anchor);
        const auto pose = camera.Get();
        for (int i = 0; i < 3; ++i) {
            const float ray = anchor[0] * lens.right_[i] + anchor[1] * lens.up_[i];
            Require(
                std::abs(pose.target_[i] + pose.radius_ * ray - ray) < .001f,
                "Cursor drift during wheel burst");
        }
    }
    const auto pivot = camera.Get().target_;
    camera.SetZoom(.66f);
    Require(camera.Get().target_ == pivot, "Unmodified wheel retained a previous cursor anchor");
    camera.Finish();
    Require(
        camera.Restore(false) && camera.Get() == start && !camera.Restore(false),
        "Wheel burst generated multiple undo records");
    const std::array box{
        std::array{-50.f, -5.f, -250.f},
        std::array{ 50.f,  5.f,  250.f}
    };
    for (bool perspective : {true, false}) {
        for (float polar : {-120.f, 0.f, 60.f, 180.f}) {
            for (float width : {380.f, 1280.f}) {
                const OrbitPose from{
                    42.f, polar, 1.f, {7, 8, 9},
                       37.f
                };
                const auto pose  = FittedPose(from, box, width, 720, 1, perspective);
                const auto basis = BasisFor(pose);
                Require(
                    pose.heading_ == 42 && pose.polar_ == polar && pose.roll_ == 37 &&
                        pose.target_ == std::array<float, 3>{},
                    "Focus changed orientation");
                for (int k = 0; k < 8; ++k) {
                    float x = 0, y = 0, depth = 0;
                    for (int i = 0; i < 3; ++i) {
                        const float p = box[(k >> i) & 1][i];
                        x += p * basis.right_[i];
                        y += p * basis.up_[i];
                        depth += p * basis.eye_[i];
                    }
                    const float span  = pose.radius_ - (perspective ? depth / kEyeDistance : 0);
                    const float scale = std::min(width, 720.f) / (kFrameSpan * span);
                    Require(
                        span > 0 && std::abs(x * scale) <= .361f * width &&
                            std::abs(y * scale) <= .361f * 720.f,
                        "Clipped focus bounds");
                }
            }
        }
    }
    const auto point = FittedPose(start, {box[1], box[1]}, 1280, 720, 1, true);
    Require(point.target_ == box[1] && point.radius_ == .125f, "Lost vertex context");
    camera.Begin();
    camera.Frame(box[0], .7f);
    camera.Frame(point.target_, point.radius_);
    camera.Finish();
    Require(
        camera.Restore(false) && camera.Get() == start && camera.Restore(true) &&
            camera.Get() == point,
        "Frame selection should undo and redo once");
}

/**
 * @brief Clipboard padding must not reject valid entries or hide invalid fields.
 */
void TestPastedTokens() {
    PrinterModel printer;
    printer.address_ = FormToken("  printer.local\r\n");
    printer.port_ = FormToken("\t65535 ");
    Require(printer.address_ == "printer.local" && printer.HasAddress() && printer.HasPort(),
            "Clipboard padding was treated as part of the address");
    for (auto port : {"", "0", "-1", "65536", "8080x", "8 080"}) {
        printer.port_ = port;
        Require(!printer.HasPort(), "Invalid printer port accepted");
    }
    printer.address_ = FormToken(" \t\r\n");
    Require(!printer.HasAddress(), "Whitespace alone is not an address");
    printer.address_ = FormToken("first second");
    Require(!printer.HasAddress(), "Two addresses were merged");
}

/**
 * @brief Keyboard and popup commands must operate on the same selection domain.
 */
void TestViewportSelectionKeys() {
    State state;
    state.selected_objects_ = {0};
    const auto key = [&](std::uint32_t symbol, bool ctrl = false, bool alt = false,
                         bool command = false, bool shift = false) {
        return SelectionKey(state, XOS::UI::KeyEvent{
            .symbol_ = symbol, .pressed_ = true, .shift_ = shift, .control_ = ctrl,
            .alt_ = alt, .super_ = command});
    };
    const auto action = [](MeshAction value) {
        return std::pair{Command::MESH_ACTION, static_cast<int>(value)};
    };
    Require(key('a', true) == std::pair{Command::OBJECT_ALL, 0} &&
                key('i', false, false, true) == std::pair{Command::OBJECT_INVERT, 0},
            "Scene select all and invert");
    for (auto symbol : {8, 127, 0xff08, 0xffff, 0xff9f}) {
        Require(key(symbol) == std::pair{Command::DELETE_SELECTED, 0} &&
                    !key(symbol, true) && !key(symbol, false, true),
                "Only unmodified scene deletion keys may remove a root");
    }
    state.objects_[0].locked_ = true;
    Require(!key(127) && !ActionsForViewport(state).removable_, "Protect locked object");
    state.objects_[0].locked_ = false;
    state.repair_workspace_ = true;
    Require(!key(127) && !key('a') && !ActionsForViewport(state).clearable_,
            "Protect the mesh under inspection");
    state.repair_workspace_ = false;
    state.mode_ = Mode::SCULPT;
    AioModel editor;
    editor.Restore(state);
    editor.Apply(Command::DESELECT_ALL, 0);
    Require(editor.Get().Single() && !key(127) && !ActionsForViewport(state).clearable_,
            "A delayed scene command must not detach a sculpt session");
    state.mode_ = Mode::EDIT;
    Require(!key(127) && key('/') == std::pair{Command::MESH_ISOLATE, 0},
            "Empty component selection must not delete the edited object");
    state.parts_ = {1};
    Require(key('a') == action(MeshAction::ALL) && key('A', true) == action(MeshAction::ALL) &&
                key('a', false, false, true) == action(MeshAction::ALL) &&
                key('i', true) == action(MeshAction::INVERT) &&
                key('a', false, true) == std::pair{Command::MESH_CLEAR, 0},
            "Selection shortcuts should use components in mesh edit");
    Require(ActionsForViewport(state).parts_ && key(127) == action(MeshAction::REMOVE) &&
                !key('a', true, true) && !key('a', false, false, false, true),
            "Unrelated modifier chords must leave the component selection alone");
    state.mesh_busy_ = true;
    Require(!key(127) && !key('/') && !key('a'), "Do not mutate an in-flight mesh");
    state.mesh_busy_ = false;
    state.mesh_error_ = true;
    Require(!state.CanInspectSubdivision(), "Selection errors should stay with the tool");
    state.subdivision_failed_ = true;
    Require(state.CanInspectSubdivision(), "A rejected subdivision needs a mesh check");
    state.project_busy_ = true;
    Require(!state.CanInspectSubdivision(), "Do not inspect while replacing the document");
    state.project_busy_ = false;
    editor.Restore(state);
    editor.Apply(Command::MODE, static_cast<int>(Mode::OBJECT));
    Require(!editor.Get().subdivision_failed_ && editor.Get().Single(),
            "Opening inspection should retain the object and retire the subdivision warning");
    state.menu_ = Menu::THEME;
    Require(!key(127) && !key('a', true), "A popup owns its keyboard commands");
}

/**
 * @brief Verify neutral release, opposite sectors, hysteresis and exact named views.
 */
void TestDashboardViewWheel() {
    const OrbitPose start{
        27, 43, .75f, {4, 5, 6}
    };
    const auto sector = [](float degrees, int previous) {
        const float angle = degrees * std::numbers::pi_v<float> / 180.f;
        return WheelSector(104.f * std::sin(angle), -104.f * std::cos(angle), previous);
    };
    Require(WheelSector(0, 0, 2) == -1 && WheelSector(51, 0, -1) == -1, "Neutral center");
    Require(WheelSector(0, -52, -1) == 0 && WheelSector(0, 512, -1) == 3, "Radial extent");
    Require(sector(-31, 0) == 0 && sector(-33, 0) == 5, "Counterclockwise hysteresis");
    Require(sector(31, 0) == 0 && sector(33, 0) == 1, "Clockwise hysteresis");
    constexpr std::array kExpected = {3, 2, 1, -3, -2, -1};
    for (int i = 0; i < 6; ++i) {
        const int index = sector(i * 60.f, -1);
        Require(index == i && kWheelAxes[index] == kExpected[i], "Wheel geometry");
        const int  axis = kWheelAxes[index];
        const auto view = DirectionView(start, axis);
        Require(view == DirectionView(view, axis), "A repeated wheel choice must not reverse");
        Require(view.target_ == start.target_ && view.radius_ == start.radius_, "Pan and zoom");
        Require(
            BasisFor(view).eye_[std::abs(axis) - 1] * (axis > 0 ? 1 : -1) > .9999f,
            "Camera facing");
    }
}

/**
 * @brief Check all six cardinal directions and direct reversal at the poles.
 */
void TestAxes() {
    const OrbitPose      pose{60, 60, .75f};
    XOS::Common::RunLoop loop(16);
    auto                 events = std::make_shared<WindowEvents>(loop.GetTaskRunner());
    SphericalCamera      camera(events);
    for (const int axis : {1, 2, 3, -1, -2, -3}) {
        const auto target = AxisView(pose, axis);
        Require(target.axis_view_ == axis && AxisView(target, axis).axis_view_ == -axis &&
                    DirectionView(pose, axis) == target,
                "Wheel and gizmo must select the same standard projection");
        camera.Replay(target);
        camera.Drag(target, .1f, -.15f, {400, 300});
        camera.Step(.9f);
        camera.SetZoom(.48f, {24, 18});
        const auto panned = camera.Get();
        Require(panned.axis_view_ == axis && CameraChanged(panned).StandardView() &&
                    CameraChanged(panned).Read() == panned,
                "Pan or zoom released a standard view");
        camera.Drag(panned, .04f, .013f);
        Require(!camera.Get().axis_view_ && !CameraChanged(camera.Get()).StandardView() &&
                    camera.Get().target_ == panned.target_ && camera.Get().radius_ == panned.radius_,
                "Orbit should release only the projection override");
        Require(camera.Restore(false) && camera.Get() == panned && camera.Restore(true) &&
                    !camera.Get().axis_view_,
                "Undo and redo lost standard view state");
        camera.Replay(target);
        camera.Begin();
        camera.Drag(target, 0, 0);
        Require(camera.Get().axis_view_ == axis, "Click lost orthographic lock");
        for (float dx : {.001f, .12f, 0.f, -.15f}) {
            camera.Drag(target, dx, 0);
            Require(!camera.Get().axis_view_ && camera.Get().radius_ == target.radius_ &&
                        camera.Get().target_ == target.target_,
                    "Crossing the press position recaptured the standard view");
        }
        camera.Finish();
        Require(camera.Restore(false) && camera.Get() == target,
                "Interrupted orbit created more than one history item");
        const auto frame    = BasisFor(target);
        const auto opposite = BasisFor(AxisView(target, axis));
        const int  front    = axis > 0 ? axis - 1 : 2 - axis;
        const auto order    = AxisOrder(frame);
        Require(order.back() == front && order.front() == (front + 3) % 6, "Occluded near axis");
        const auto  index = std::abs(axis) - 1;
        const float sign  = axis > 0 ? 1.f : -1.f;
        Require(sign * frame.eye_[index] > .9999f && target.radius_ == pose.radius_, "Axis snap");
        Require(sign * opposite.eye_[index] < -.9999f, "Opposite view");
        Require(
            std::abs(frame.up_[index]) < .0001f && std::abs(frame.right_[index]) < .0001f,
            "Axis projection");
    }
    for (const float polar : {0.f, 23.f, 109.f, 180.f}) {
        const auto basis = BasisFor({-54.f, polar, 1.f, {}, 71.f});
        const auto fitted = BasisFor(PlaneView(basis.eye_, basis.right_));
        for (int i = 0; i < 3; ++i) {
            Require(std::abs(fitted.eye_[i] - basis.eye_[i]) < .0001f &&
                    std::abs(fitted.right_[i] - basis.right_[i]) < .0001f, "Normal view");
        }
    }
    for (const float pole : {0.f, 180.f, -180.f}) {
        const auto before = BasisFor({45, pole - .01f, 1});
        const auto after  = BasisFor({45, std::remainder(pole + .01f, 360.f), 1});
        for (int i = 0; i < 3; ++i) {
            Require(
                std::abs(before.up_[i] - after.up_[i]) < .001f &&
                    std::abs(before.right_[i] - after.right_[i]) < .001f,
                "Pole crossing flipped the view");
        }
    }
    Require(AxisView(pose, 0) == pose && AxisView(pose, 4) == pose, "Invalid axis");
}

/**
 * @brief Reject only ancestors, preserving sibling subscribers, windows and later gestures.
 */
void TestFeedback() {
    XOS::Common::RunLoop loop(16);
    WindowEvents         first(loop.GetTaskRunner());
    WindowEvents         second(loop.GetTaskRunner());
    int                  original = 0;
    int                  sibling  = 0;
    int                  relayed  = 0;
    const auto           a        = first.Subscribe<int>([&](int value) {
        ++original;
        Require(original <= 2, "Recursive event escaped");
        Require(!first.Publish(value + 1), "Direct recursion");
        Require(!first.TryPost(value + 2), "Queued self-delivery");
        Require(second.Publish(value), "Independent window");
        Require(first.Publish(true), "First branch");
    });
    const auto           b        = first.Subscribe<bool>([&](bool) {
        ++relayed;
        Require(!first.Publish(99), "Indirect recursion");
    });
    const auto           other    = second.Subscribe<int>(
        [&](int value) { Require(!first.Publish(value), "Cross-window return"); });
    const auto observer = first.Subscribe<int>([&](int) {
        ++sibling;
        Require(first.Publish(false), "Second branch");
    });
    Require(first.Publish(1) && first.Publish(1), "Consecutive roots");
    Require(original == 2 && sibling == 2 && relayed == 4, "Fan-out or path cleanup");
}

/**
 * @brief Carry ancestry through queued deliveries, worker handoffs and animation ticks.
 */
void TestDeferredFeedback() {
    XOS::Common::RunLoop     loop(16);
    WindowEvents             events(loop.GetTaskRunner());
    std::function<void(int)> tick;
    int                      calls   = 0;
    int                      pending = 0;
    const auto               a       = events.Subscribe<int>([&](int) {
        ++calls;
        Require(calls <= 2, "Deferred recursion escaped");
        Require(events.TryPost(true), "First asynchronous hop");
        tick = WindowEvents::Continue([&](int frame) {
            Require(!events.Publish(frame), "Frame ancestry");
            Require(events.Publish(1.f), "Frame delivery");
        });
    });
    const auto               b       = events.Subscribe<bool>([&](bool) {
        Require(!events.TryPost(2), "Queued return");
        Require(!events.Publish(2), "Synchronous return from queue");
        std::thread worker(WindowEvents::Continue([&] {
            if (events.TryPost('w')) {
                ++pending;
            }
        }));
        worker.join();
    });
    const auto               c       = events.Subscribe<char>([&](char) {
        Require(!events.Publish(3) && !events.TryPost(false), "Worker ancestry");
        --pending;
    });
    int                      frames  = 0;
    const auto               frame   = events.Subscribe<float>([&](float) { ++frames; });
    Require(events.TryPost(1), "Independent queued root");
    Require(loop.RunUntilIdle() == 3 && calls == 1 && pending == 0, "Queued path");
    tick(1);
    tick(2);
    Require(frames == 2 && events.Publish(1), "New frame or gesture blocked");
    Require(loop.RunUntilIdle() == 2 && calls == 2 && pending == 0, "Worker delivery");
}

/**
 * @brief Verify command-level routing and cleanup after a failing listener.
 */
void TestCommandFeedback() {
    XOS::Common::RunLoop loop(16);
    auto                 events   = std::make_shared<WindowEvents>(loop.GetTaskRunner());
    const auto           send     = ActionPublisher(events);
    int                  actions  = 0;
    const auto           listener = ListenActions(*events, [&](Command command, int value) {
        Require(++actions <= 4, "Recursive command escaped");
        if (command == Command::MODE) {
            send(Command::VIEW_AXIS, 1);
        } else {
            send(Command::MODE, value + 1);
        }
    });
    send(Command::MODE, 0);
    send(Command::MODE, 1);
    Require(actions == 4, "Different commands share an envelope");
    const auto failing = events->Subscribe<int>([](int) { throw std::logic_error("listener"); });
    bool       threw   = false;
    try {
        events->Publish(1);
    } catch (const std::logic_error&) {
        threw = true;
    }
    failing.Unsubscribe();
    Require(threw && events->Publish(1), "Exception poisoned delivery context");
}

/**
 * @brief Reproduce a view subscriber feeding another axis request back on every frame.
 */
void TestCameraFeedback() {
    XOS::Common::RunLoop       loop(16);
    const auto                 events = std::make_shared<WindowEvents>(loop.GetTaskRunner());
    const auto                 send   = ActionPublisher(events);
    SphericalCamera            camera(events);
    std::function<void(float)> frame;
    int                        requests = 0;
    int                        updates  = 0;

    /*
     * Simulate the native display clock after the original action has returned.
     */
    const auto commands = ListenActions(*events, [&](Command command, int axis) {
        Require(command == Command::VIEW_AXIS && axis == 1, "Camera feedback escaped");
        ++requests;
        frame = WindowEvents::Continue([&](float angle) { camera.Orient(angle, 90); });
    });
    const auto observer = events->Subscribe<CameraChanged>([&](const CameraChanged&) {
        ++updates;
        send(Command::VIEW_AXIS, 2);
    });
    send(Command::VIEW_AXIS, 1);
    frame(70);
    frame(80);
    frame(90);
    Require(requests == 1 && updates == 3, "Camera feedback or lost frames");
    send(Command::VIEW_AXIS, 1);
    Require(requests == 2, "Subsequent user action suppressed");
}

/**
 * @brief Ensure queued events return to the owner and respect cancellation and shutdown.
 */
void TestWorkers() {
    XOS::Common::RunLoop loop(512);
    auto                 events = std::make_shared<WindowEvents>(loop.GetTaskRunner());
    const auto           owner  = std::this_thread::get_id();
    const CameraChanged  snapshot({11, 23, 1});
    int                  received = 0;
    const auto       listener = events->Subscribe<CameraChanged>([&](const CameraChanged& event) {
        Require(owner == std::this_thread::get_id(), "UI thread required");
        Require(event.Read() == snapshot.Read(), "Corrupt snapshot");
        ++received;
    });
    std::atomic<int> blocked{0};
    std::atomic<int> accepted{0};
    std::array<std::thread, 4> workers;
    for (auto& worker : workers) {
        worker = std::thread([&, events] {
            try {
                events->Publish(snapshot);
            } catch (const std::logic_error&) {
                ++blocked;
            }
            for (int index = 0; index < 64; ++index) {
                if (events->TryPost(snapshot)) {
                    ++accepted;
                }
            }
        });
    }
    for (auto& worker : workers) {
        worker.join();
    }
    Require(blocked == 4 && accepted == 256 && received == 0, "Worker handoff");
    loop.RunUntilIdle();
    Require(received == 256, "Incomplete delivery");
    Require(events->TryPost(snapshot), "Queue after draining");
    listener.Unsubscribe();
    loop.RunUntilIdle();
    Require(received == 256, "Late callback after unsubscribe");
    const auto late = events->Subscribe<CameraChanged>([&](const CameraChanged&) { ++received; });
    Require(events->TryPost(snapshot), "Queue before close");
    events.reset();
    loop.RunUntilIdle();
    Require(received == 256, "Late callback after close");
}

}

/**
 * @brief Run the native camera and event regression suite.
 * @return Zero when all invariants hold.
 */
int main() {
    TestAppearance();
    TestCameraLens();
    TestRenderInspector();
    TestFinishes();
    TestTabStrip();
    TestTabDrag();
    TestDocuments();
    TestSphericalCamera();
    TestOrbitMotion();
    TestZoomMotion();
    static_assert(WireVisibility(.2f) > 0 && WireVisibility(4) == 1);
    static_assert(WireVisibility(.75f) < WireVisibility(2.f));
    static_assert(WireVisibility(.54f) < .06f && WireVisibility(8) == 1);
    TestLighting();
    TestRenderLightSessions();
    TestFocusAndZoom();
    TestFrameRange();
    TestFrameMotion();
    TestToolPolicy();
    TestProportionalScale();
    TestPoseReset();
    TestObjectVisibility();
    TestToolContinuity();
    TestMeasurement();
    TestHandleMotion();
    TestExportScope();
    TestEditScroll();
    TestHistory();
    TestHistoryLifetime();
    TestDocumentHistory();
    TestHandPan();
    TestDashboardSelection();
    TestBulkSelection();
    TestBrushInteraction();
    TestXraySelection();
    TestSculptWorkflow();
    TestFindingNavigation();
    TestSculptReport();
    TestObjectEditing();
    TestLargeScene();
    TestSceneHierarchy();
    TestObjectRemoval();
    TestAxes();
    TestPastedTokens();
    TestViewportSelectionKeys();
    TestDashboardViewWheel();
    TestGizmoProjection();
    TestFeedback();
    TestDeferredFeedback();
    TestCommandFeedback();
    TestCameraFeedback();
    TestWorkers();
    std::cout << "Sr3D orbit and event tests passed\n";
    return 0;
}
