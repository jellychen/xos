/**
 * @file selection.cc
 * @brief Resolve model clicks and transform gestures in the displayed Nerion camera.
 */

#include "renderer.h"
#include "remesh-layer.h"
#include "construction-grid.h"
#include "app/sr3d/model/mesh-version.h"
#include "app/sr3d/model/rig-view.h"
#include "render-quality.h"
#include "view-fit.h"
#include "app/sr3d/event/render-request.h"
#include "common/functional/scope-exit.h"
#include "app/sr3d/event/selection.h"
#include "components/nerion/scene/camera/axes.h"
#include "components/nerion/scene/camera/viewport.h"
#include "components/nerion/scene/object-transform.h"
#include <glm/geometric.hpp>
#include "components/nerion/renderable/transformer.h"
#include "components/nerion/renderable/haft.h"
#include "components/nerion/renderable/coordinate.h"
#include "components/nerion/scene/group.h"
#include "components/nerion/renderable/light-gizmo.h"
#include "components/nerion/scene/scene.h"
#include "components/nerion/scene/query/raycaster.h"

#include <cmath>
#include <limits>
#include <utility>

namespace XOS::Sr3d::Detail {
namespace {

/**
 * @brief Apply the same exterior contour to every drawable of an imported element.
 * @param node Selected document root or a descendant, excluding scene helpers.
 * @param selected Whether to add or clear the selection contour.
 */
void OutlineSubtree(Nerion::Object3D& node, bool selected) {
    if (selected) {
        node.outline_ = Nerion::ObjectOutline{
            1.5f, {1.f, .72f, .018f, 1.f}
        };
    } else {
        node.outline_.reset();
    }
    for (const auto& child : node.Children()) {
        OutlineSubtree(*child, selected);
    }
}

/**
 * @brief Limit displayed handles to the current transform tool.
 * @param tool Active object toolbar entry.
 * @return Complete control for selection or a single operation family.
 */
Nerion::Transformer::Mode HandlesFor(ViewportTool tool) {
    using Mode = Nerion::Transformer::Mode;
    switch (tool) {
    case ViewportTool::MOVE:   return Mode::TRANSLATE;
    case ViewportTool::ROTATE: return Mode::ROTATE;
    case ViewportTool::SCALE:  return Mode::SCALE;
    default:                   return Mode::ALL;
    }
}

}

/**
 * @brief Separate changes to the displayed controls from changes to the lighting solution.
 * @param sceneChanged Whether the trace worker needs a new snapshot.
 */
void DashboardRenderer::Invalidate(bool sceneChanged) {
    if (input_.TraceGuides()) {
        guide_layer_->Invalidate();
    }
    if (const auto view = view_.lock()) {
        view->Invalidate();
    }
    if (sceneChanged && input_.trace_.output_samples_) {
        if (const auto bus = events_.lock()) {
            bus->Publish(input_.trace_);
        }
    }
}

/**
 * @brief Reset transient input and restore an interrupted transformation.
 */
void DashboardRenderer::Cancel() {
    CancelTransform();
    CancelPointer();
    control_press_.reset();
    brushing_    = false;
    contour_     = {};
    cut_pressed_ = false;
}

/**
 * @brief Only the projected canvas interaction depends on the current camera.
 */
void DashboardRenderer::CancelPointer() {
    CancelLight();
    press_.reset();
    box_     = false;
    marquee_ = SkRect::MakeEmpty();
    if ((haft_ && haft_->Cancel()) || transformer_->Cancel()) {
        Invalidate();
    }
}

void DashboardRenderer::Capture(const RenderRequest& request) {
    if (!scene_ || !camera_ || wire_size_.isEmpty() || !request.submit_) {
        return;
    }
    std::vector<Nerion::Object3D*> hidden;
    const auto hide = [&](Nerion::Object3D& node) {
        if (node.visible_) {
            hidden.push_back(&node);
            node.visible_ = false;
        }
    };
    const bool outlines = scene_->object_outlines_enabled_;
    const auto restore = Common::ScopeExit([&]() noexcept {
        for (auto* node : hidden) {
            node->visible_ = true;
        }
        scene_->object_outlines_enabled_ = outlines;
        if (input_.finish_split_) {
            UpdateComparison(input_.finish_split_);
        }
    });
    if (input_.finish_split_) {
        UpdateComparison(0);
    }
    /*
     * The repair tint belongs to the viewport, including for an explicitly
     * requested capture made before the preview is dismissed.
     */
    if (input_.surface_ && wire_) hide(*wire_);
    if (repair_overlay_) {
        hide(*repair_overlay_);
    }
    for (const auto& child : scene_->Children()) {
        if (dynamic_cast<Nerion::Coordinate*>(child.get())) {
            hide(*child);
        }
    }
    for (std::size_t i = 0; i < std::min(entries_.size(), input_.objects_.size()); ++i) {
        if (input_.objects_[i].reference_) {
            hide(*entries_[i].root_);
        }
    }
    scene_->object_outlines_enabled_ = false;
    // The initial wire frame is expressed in scene units until the first native layout.
    auto size = wire_size_;
    if (const auto view = view_.lock(); view && !view->GetBounds().isEmpty()) {
        size = SkSize::Make(view->GetBounds().width(), view->GetBounds().height());
    }
    request.submit_(*scene_, *camera_,
                    {int(std::round(size.width())), int(std::round(size.height()))});
}

void DashboardRenderer::ReleaseSelection() {
    remesh_layer_.reset();
    surface_material_.reset();
    picker_.Reset();
    rig_epoch_.reset();
    SyncRig({});
    CancelLight();
    if (input_.finish_split_) {
        UpdateComparison(0);
    }
    for (auto& entry : entries_) {
        entry.finish_.reset();
    }
    ShowMatcap(-1);
    if (ambient_) {
        SetLighting({}, -1, false);
    }
    Cancel();
    transformer_->Detach();
    for (int i : input_.selection_) {
        if (i >= 0 && std::size_t(i) < entries_.size()) {
            OutlineSubtree(*entries_[i].root_, false);
        }
    }
    probe_ = {};
    ClearRepairOverlay();
    if (wire_) {
        wire_->Remove();
        wire_.reset();
    }
    wire_buffers_ = {};
    scene_->background_.reset();
    if (input_.high_quality_ || input_.render_) {
        SetRenderQuality(*scene_, false);
    }
    if (input_.trace_.output_samples_) {
        if (const auto bus = events_.lock()) {
            bus->Publish(TraceViewport{});
        }
    }
    const bool hadGuides = input_.TraceGuides();
    input_ = ObjectInteraction{};
    if (hadGuides) {
        if (const auto view = view_.lock(); view && camera_) {
            ComposeLayers(*view);
        } else {
            guide_layer_->SetContent({});
        }
    }
    input_.objects_.clear();
    model_   = pivot_;
    extents_ = {};
    ClearLoop();
}

/**
 * @brief Apply toolbar and scene selection changes without replacing scene objects.
 * @param input Object workspace snapshot.
 */
void DashboardRenderer::SetInteraction(const ObjectInteraction& input) {
    if (input.handle_tool_ != input_.handle_tool_ || input.active_ != input_.active_ ||
        input.edit_ != input_.edit_ || input.domain_ != input_.domain_) {
        edit_scroll_.Interrupt();
    }
    ShowMatcap(input.matcap_);
    if (input_ == input) {
        return;
    }
    if (light_motion_ || light_start_) {
        // A layout refresh can repeat the committed rig during a captured drag.
        // Compare that baseline without replacing the lamp currently under the pointer.
        const auto index = input_.active_light_;
        if (index >= 0 && input.active_light_ == index &&
            std::size_t(index) < input.lighting_.lamps_.size() &&
            std::size_t(index) < input_.lighting_.lamps_.size()) {
            const auto& base = light_start_ ? *light_start_ : light_motion_->lamp_;
            if (input.lighting_.lamps_[index] == base) {
                auto displayed = input;
                displayed.lighting_.lamps_[index] = input_.lighting_.lamps_[index];
                if (displayed == input_) {
                    return;
                }
            }
        }
        CancelLight();
    }
    if (input_.trace_.output_samples_ && input.trace_.output_samples_ &&
        input_.trace_ != input.trace_) {
        // Budget adjustments don't touch scene resources or rebind the transform controls.
        const auto previous = std::exchange(input_.trace_, input.trace_);
        if (input_ == input) {
            if (const auto bus = events_.lock()) {
                auto settings = input.trace_;
                settings.controls_only_ = true;
                bus->Publish(settings);
            }
            return;
        }
        input_.trace_ = previous;
    }
    if (input_.trace_.output_samples_ && !input.trace_.output_samples_) {
        if (const auto bus = events_.lock()) {
            bus->Publish(TraceViewport{});
        }
    }
    const bool objectsChanged = input.objects_ != input_.objects_;
    if (objectsChanged || input.active_ != input_.active_ ||
        input.remesh_preview_ != input_.remesh_preview_) {
        /*
         * Restore the authored child before replacing topology or releasing an entry.
         */
        remesh_layer_.reset();
    }
    if (objectsChanged) {
        ResetRigs();
        playback_.reset();
    }
    const auto groundVisible = [](const ObjectInteraction& view) {
        return (!view.render_ || view.light_guides_) &&
               !(view.surface_ && (view.surface_->work_.Locked() || !view.surface_->view_.overlays_));
    };
    const bool sculpt = input.matcap_ >= 0;
    if (groundVisible(input) != groundVisible(input_) || sculpt != (input_.matcap_ >= 0)) {
        for (const auto& child : scene_->Children()) {
            if (const auto grid = std::dynamic_pointer_cast<Nerion::Coordinate>(child)) {
                grid->visible_    = groundVisible(input);
                grid->grid_alpha_ = sculpt ? .6f * kGridAlpha : kGridAlpha;
            }
        }
    }
    if (input.lighting_ != input_.lighting_ || input.active_light_ != input_.active_light_ ||
        input.light_guides_ != input_.light_guides_ || input.render_ != input_.render_) {
        if (input.render_ != input_.render_) {
            if (input.render_) {
                scene_->background_ = Nerion::Color{.031f,.032f,.035f,1.f};
            } else {
                scene_->background_.reset();
            }
            if (ambient_) {
                SetLighting({}, -1, false);
            }
            if (!input.render_) {
                for (auto& entry : entries_) {
                    entry.finish_.reset();
                }
            }
        }
        auto rig = input.lighting_;
        rig.enabled_ |= input.render_;
        SetLighting(rig, input.active_light_, input.light_guides_);
        if (input.render_) {
            scene_->ClearOverrideMaterial();
        }
    }
    if (input.high_quality_ != input_.high_quality_ || input.raster_ != input_.raster_ ||
        input.render_ != input_.render_) {
        SetRenderQuality(*scene_, input.high_quality_, kFrameSpan * fit_, input.raster_);
    }
    // Changing to temporary smooth or publishing a queued stroke must keep pointer capture.
    const bool keepStroke =
        brushing_ && input.active_ == input_.active_ && input.brush_radius_ && !input.busy_;
    if (!keepStroke) {
        Cancel();
    }
    /*
     * Plain object selections retain visibility, evaluated geometry and shading.
     * Mode transitions must still unmount edit overlays and restore materials.
     */
    const auto plain = [](const ObjectInteraction& state) {
        return state.enabled_ && !state.edit_ && !state.render_ && !state.brush_radius_ &&
               !state.rig_ && !state.isolate_ && !state.inspecting_ && state.matcap_ < 0;
    };
    const bool reuse = !objectsChanged && plain(input_) && plain(input) &&
                       entries_.size() == input.objects_.size();
    const auto count = std::min(entries_.size(), input.objects_.size());
    if (!reuse) {
        for (std::size_t i = 0; i < count; ++i) {
            if (input.objects_[i].reference_) {
                entries_[i].root_->SetOpacity(input.objects_[i].reference_opacity_ * .01f);
            }
            entries_[i].root_->visible_ =
                !input.objects_[i].hidden_ &&
                (!input.isolate_ || i == static_cast<std::size_t>(input.active_));
        }
    }
    surface_material_.reset();
    if (input_.surface_ &&
        input_.active_ >= 0 && std::size_t(input_.active_) < entries_.size()) {
        auto& root = entries_[input_.active_].root_;
        if (root && !root->Children().empty()) root->Children().front()->visible_ = true;
    }
    const bool cutting = input.edit_ && (input.handle_tool_ == MeshHandle::LOOP_CUT ||
                                        input.handle_tool_ == MeshHandle::KNIFE);
    if (input_.finish_split_ && (!input.finish_split_ || input_.active_ != input.active_)) {
        UpdateComparison(0);
    }
    // A drag preview can temporarily replace the displayed version behind input_.
    // Never retain its buffers when restoring the document after cancellation.
    const bool keepOverlay = !objectsChanged && wire_ && input.SameEditOverlay(input_) &&
                             size_t(input.active_) < count &&
                             entries_[input.active_].version_ == input.objects_[input.active_].version_;
    const bool changed = !reuse && !keepOverlay && UpdateTopology(input);
    if (!reuse) {
        for (std::size_t i = 0; i < count; ++i) {
            SyncShading(entries_[i], i, input);
        }
    }
    UpdateRepairOverlay(input);
    if ((changed && !Cutting()) || input_.active_ != input.active_ || input_.domain_ != input.domain_ ||
        input_.handle_tool_ != input.handle_tool_ ||
        (Cutting() && input_.knife_shape_ != input.knife_shape_) ||
        (!Cutting() && input_.pick_through_ != input.pick_through_) ||
        input_.isolate_ != input.isolate_ || objectsChanged || !input.edit_ ||
        (input.busy_ && !Cutting())) {
        edge_click_ = {};
        ClearLoop();
    }
    const bool recompose    = input_.TraceGuides() != input.TraceGuides();
    const bool sceneChanged = !input.trace_.output_samples_ || input_.trace_ != input.trace_ ||
                              input_.lighting_ != input.lighting_ ||
                              objectsChanged || changed;
    const bool selected = input.MeshHandles();
    const bool regroup  = changed || input_.selection_ != input.selection_ ||
                         input_.active_ != input.active_ || input_.MeshHandles() != selected ||
                         input_.global_axes_ != input.global_axes_;
    if (regroup) {
        transformer_->Detach();
        for (const auto i : input_.selection_) {
            if (!selected || !input.selection_.contains(i)) {
                if (reuse && entries_[i].shading_) {
                    SyncShading(entries_[i], i, input);
                }
                OutlineSubtree(*entries_[i].root_, false);
            }
        }
        if (selected) {
            for (const auto i : input.selection_) {
                if (changed || !input_.MeshHandles() || !input_.selection_.contains(i)) {
                    if (reuse && entries_[i].shading_) {
                        SyncShading(entries_[i], i, input);
                    }
                    OutlineSubtree(*entries_[i].root_, true);
                }
            }
        }
    }
    if (!input.brush_radius_ || input_.active_ != input.active_ ||
        objectsChanged || !input.symmetry_) {
        probe_ = {};
    }
    if (!input.surface_ || !input_.surface_ || input.active_ != input_.active_ ||
        input.surface_->InsertingKnot() != input_.surface_->InsertingKnot() ||
        input.surface_->rectangle_ != input_.surface_->rectangle_ ||
        input.surface_->op_.plane_ != input_.surface_->op_.plane_ ||
        input.surface_->curve_group_ != input_.surface_->curve_group_ ||
        input.surface_->curve_ != input_.surface_->curve_ ||
        (input_.surface_->motion_ && !input.surface_->motion_) ||
        (input_.surface_->curve_change_ && !input.surface_->curve_change_) ||
        input.surface_->filter_ != input_.surface_->filter_ || input.tool_ != input_.tool_ ||
        ((input_.surface_->op_.Sketch() || input_.surface_->op_.Stroke()) && (input_.surface_->op_.tool_ != input.surface_->op_.tool_ ||
            input_.surface_->Drawing() != input.surface_->Drawing())) ||
        (input_.surface_->Selected() && !input.surface_->Selected())) surface_gesture_ = {};
    if (input.surface_ && input_.surface_ &&
        input.surface_->extrude_pick_ != input_.surface_->extrude_pick_) {
        surface_gesture_.extrude_ = {};
        surface_gesture_.press_.reset();
    }
    // The stored axis projections depend on the last click. A numeric edit,
    // undo or redo can move that anchor without a mouse event.
    if (input.surface_ && input_.surface_ && input.surface_->PointStroke() &&
        (input.surface_->planar_ != input_.surface_->planar_ ||
        input.surface_->snap_ != input_.surface_->snap_ ||
        input.surface_->grid_ != input_.surface_->grid_ ||
        input.surface_->view_.spacing_ != input_.surface_->view_.spacing_ ||
        input.surface_->view_.faces_ != input_.surface_->view_.faces_ ||
        input.surface_->view_.curves_ != input_.surface_->view_.curves_ ||
        input.surface_->view_.edges_ != input_.surface_->view_.edges_ ||
        input.surface_->view_.controls_ != input_.surface_->view_.controls_ ||
        input.surface_->view_.axes_ != input_.surface_->view_.axes_ ||
        input.surface_->view_.face_points_ != input_.surface_->view_.face_points_ ||
        input.surface_->view_.curve_points_ != input_.surface_->view_.curve_points_ ||
        input.surface_->view_.lens_ != input_.surface_->view_.lens_ ||
        input.surface_->wire_ != input_.surface_->wire_ ||
        input.surface_->op_.path_ != input_.surface_->op_.path_ ||
         input.surface_->op_.depths_ != input_.surface_->op_.depths_)) {
        auto reference = surface_gesture_.reference_;
        surface_gesture_ = {};
        surface_gesture_.reference_ = reference;
    }
    SyncRig(input);
    input_ = input;
    if (Cutting() && input_.knife_shape_ && !knife_points_.empty()) DrawKnife(knife_cursor_);
    if (input_.remesh_preview_ && input_.active_ >= 0 &&
        std::size_t(input_.active_) < entries_.size()) {
        const auto& entry = entries_[input_.active_];
        if (!remesh_layer_ && !entry.root_->Children().empty()) {
            remesh_layer_ = std::make_shared<RemeshLayer>(
                *entry.root_, entry.residual_, *input_.remesh_preview_);
        }
        if (remesh_layer_) {
            remesh_layer_->Show(input_.remesh_view_, input_.remesh_wire_);
            UpdateComparison(input_.finish_split_);
        }
    }
    if (input_.render_) {
        for (std::size_t i = 0; i < std::min(entries_.size(), input_.objects_.size()); ++i) {
            PreviewFinish(static_cast<int>(i), input_.objects_[i].finishes_.Current());
        }
        if (input_.finish_split_) {
            UpdateComparison(input_.finish_split_);
        }
    }
    if (input.objects_.empty()) {
        model_   = pivot_;
        extents_ = {};
    } else if (regroup) {
        const auto& active = entries_.at(input.active_);
        model_             = active.root_;
        extents_           = active.extents_;
        if (selected && (input.selection_.size() > 1 || input.global_axes_)) {
            model_ = pivot_;
            AlignPivot();
        }
        BindTransformer();
    }
    if (reverse_haft_) {
        reverse_haft_->Remove();
        reverse_haft_.reset();
    }
    if (haft_) {
        haft_->Remove();
        haft_.reset();
    }
    if (input.surface_) {
        transformer_->Detach();
        surface_gesture_.hover_ = {};
        auto& root = entries_[input.active_].root_;
        if (!root->Children().empty()) {
            const auto& version = entries_[input.active_].version_;
            root->Children().front()->visible_ = input.surface_->view_.faces_ && version &&
                version->cage_ && !version->cage_->corners_.empty();
        }
        ShowSurfaceMatcap(input.surface_->view_.matcap_);
        DrawSurface();
        SurfaceHandle();
    } else if (cutting) {
        transformer_->Detach();
        if (part_pivot_) {
            part_pivot_.reset();
            BindTransformer();
        }
        RefreshLoop();
    } else if (
        input.edit_ && !input.busy_ && input.handle_tool_ != MeshHandle::NONE &&
        !input.parts_.empty() && PrepareHandle()) {
        transformer_->Detach();
        if (part_pivot_) {
            part_pivot_.reset();
            BindTransformer();
        }
    } else if (
        input.edit_ && !input.parts_.empty() && !input.objects_[input.active_].generator_ &&
        !input.busy_ && input.tool_ != ViewportTool::HAND && PrepareParts()) {
        const bool point = input.domain_ == 0 && input.parts_.size() == 1;
        transformer_->Attach(part_pivot_)
            .SetMode(point ? Nerion::Transformer::Mode::TRANSLATE : HandlesFor(input.tool_));
    } else {
        if (part_pivot_) {
            part_pivot_.reset();
            BindTransformer();
        }
        const bool movable =
            input.tool_ != ViewportTool::HAND && input.tool_ != ViewportTool::MEASURE;
        const int light = input.active_light_;

        // A selected lamp always has one translation control, including in the select tool.
        const bool axes = input.enabled_ && movable;
        if (light >= 0 && std::size_t(light) < light_guides_.size()) {
            light_guides_[light]->translation_radius_ = axes ? kTransformRadius : 0.f;
        }
        if (axes && !input.busy_ && !input.selected_ && input.light_guides_ && light >= 0 &&
            std::size_t(light) < light_guides_.size() && light_guides_[light]->visible_) {
            transformer_->Attach(light_pivot_, Nerion::LightGizmo::kSymbolRadius + 1)
                .SetMode(Nerion::Transformer::Mode::TRANSLATE);
        } else if (
            selected && movable &&
            !(input.tool_ == ViewportTool::SELECT && !input.edit_ && !input.render_ &&
              input.selection_.size() == 1 && input.objects_[input.active_].version_ &&
              input.objects_[input.active_].version_->text_)) {
            transformer_->Attach(model_).SetMode(HandlesFor(input.tool_));
        } else {
            transformer_->Detach();
        }
    }
    if (recompose) {
        if (const auto view = view_.lock(); view && camera_) {
            ComposeLayers(*view);
        }
    }
    Invalidate(sceneChanged);
}

/**
 * @brief Resolve the nearest helper before accepting a click on a model or the floor.
 * @param event Local pointer sample.
 * @param size Viewport dimensions in logical points.
 * @return Whether this gesture belongs to the editor.
 */
bool DashboardRenderer::Pointer(const UI::PointerEvent& event, SkSize size) {
    using Type = UI::PointerEvent::Type;
    if (event.type_ == Type::CANCEL) {
        Cancel();
        return true;
    }
    if (input_.busy_ || !camera_ || (!input_.enabled_ && !input_.edit_ && !input_.render_) ||
        input_.tool_ == ViewportTool::HAND || input_.tool_ == ViewportTool::MEASURE ||
        size.isEmpty() || event.button_ != UI::PointerEvent::Button::PRIMARY) {
        return false;
    }

    const Nerion::PixelSize viewport{
        static_cast<int>(std::round(size.width())), static_cast<int>(std::round(size.height()))};
    if (input_.edit_ && input_.handle_tool_ == MeshHandle::KNIFE) {
        if (event.type_ == Type::MOVE || event.type_ == Type::DOWN ||
            (event.type_ == Type::UP && knife_drag_)) {
            KnifePointer(SkPoint::Make(event.x_, event.y_), size,
                         event.type_ == Type::DOWN, event.type_ == Type::UP);
        }
        return true;
    }
    if (input_.edit_ && input_.handle_tool_ == MeshHandle::LOOP_CUT) {
        const bool commit = event.type_ == Type::UP && cut_pressed_;
        PreviewLoop(SkPoint::Make(event.x_, event.y_), size, event.extend_selection_, commit);
        if (event.type_ == Type::DOWN) {
            cut_pressed_ = bool(preview_lines_);
        } else if (event.type_ == Type::UP) {
            cut_pressed_ = false;
        }
        return true;
    }
    if (DragLight(event, size)) {
        return true;
    }
    const Nerion::Vec2 point{event.x_, event.y_};
    /*
     * Controls use the same off-center lens and logical pixel size as the GLB.
     * The grid lives on a display-only layer and cannot claim a pointer.
     */
    Nerion::EditorControl& control =
        haft_ ? static_cast<Nerion::EditorControl&>(*haft_) : *transformer_;
    const bool faceOffset = haft_ && input_.domain_ == 2 &&
                            (input_.handle_tool_ == MeshHandle::EXTRUDE ||
                             input_.handle_tool_ == MeshHandle::INSET);
    *face_individual_ = faceOffset && event.extend_selection_;
    const auto pointerRay = [&] {
        Nerion::Raycaster ray;
        ray.visible_only_ = true;
        ray.SetFromCamera(
            {2 * point.x_ / size.width() - 1, 1 - 2 * point.y_ / size.height()},
            *camera_,
            viewport);
        return ray;
    };
    if (event.type_ == Type::DOWN) {
        // A first click may have placed a transformer directly underneath the second.
        if (input_.edit_ && input_.domain_ == 1 && !event.extend_selection_ &&
            std::chrono::steady_clock::now() - edge_click_ < std::chrono::milliseconds(430) &&
            SkPoint::Distance(edge_position_, SkPoint::Make(event.x_, event.y_)) <= 5) {
            press_         = SkPoint::Make(event.x_, event.y_);
            const auto hit = HitParts(size);
            if (hit.size() == 1 && hit.front() == edge_id_) {
                toggle_ = false;
                return true;
            }
            press_.reset();
        }
        edge_click_ = {};
        const auto helpers = pointerRay().IntersectObject(*helpers_);
        if (!helpers.empty()) {
            if (helpers.front().object_ == &control && !input_.locked_ &&
                control.PointerDown(*camera_, viewport, point)) {
                handle_motion_.Start(point);
                Invalidate(false);
            }
            return true;
        }
        press_  = SkPoint::Make(point.x_, point.y_);
        toggle_ = event.extend_selection_;
        box_    = false;
        return true;
    }
    if (event.type_ != Type::MOVE && event.type_ != Type::UP) {
        return false;
    }

    const bool active = control.Active() != Nerion::ControlHandle::NONE;
    if (active || !press_) {
        /*
         * A Shift press changes the gain of further movement, preserving the current
         * transform. Uncaptured hover and selection always use the physical pointer.
         */
        const bool precise  = !faceOffset && event.extend_selection_;
        const auto target   = active ? handle_motion_.Move(point, precise) : point;
        const bool changed  = !input_.locked_ && control.PointerMove(*camera_, viewport, target);
        const bool released = event.type_ == Type::UP && control.PointerUp();
        if (released && haft_) {
            // Drop the pointer displacement now. The worker will replace the provisional frame.
            OrientHandle();
        }
        if (changed || released) {
            // Lamp gestures already publish physical changes through LightPreview.
            const bool transformed = active && changed && input_.active_light_ < 0;
            if (!transformed && input_.TraceGuides()) {
                guide_layer_->Invalidate();
            } else {
                Invalidate(transformed);
            }
        }
        return active;
    }

    constexpr float kClickSlop = 4;
    if (box_ || std::hypot(point.x_ - press_->x(), point.y_ - press_->y()) >= kClickSlop) {
        box_     = true;
        marquee_ = SkRect::MakeLTRB(press_->x(), press_->y(), point.x_, point.y_).makeSorted();
    }
    if (event.type_ != Type::UP) {
        return true;
    }

    if (input_.edit_) {
        PartPick hit{input_.active_, input_.domain_, HitParts(size), toggle_};
        if (input_.domain_ == 1 && !box_ && !toggle_ && hit.ids_.size() == 1) {
            if (edge_click_ != std::chrono::steady_clock::time_point{} &&
                hit.ids_.front() == edge_id_) {
                hit.action_ = MeshAction::LOOP;
                edge_click_ = {};
            } else {
                edge_id_       = hit.ids_.front();
                edge_position_ = *press_;
                edge_click_    = std::chrono::steady_clock::now();
            }
        } else {
            edge_click_ = {};
        }
        CancelPointer();
        if (const auto events = events_.lock()) {
            events->Publish(hit);
        }
        return true;
    }
    ObjectSelection change{{}, toggle_};
    if (box_) {
        change.hits_ = BoxHits(size);
    } else if (const auto hit = Picker().Nearest(pointerRay())) {
        change.hits_.push_back(hit->first);
    }
    /*
     * Release capture before a synchronous selection update can remount the
     * input layer. A plain miss clears the selection, a Shift miss preserves it.
     */
    const bool publish = change.ShouldPublish(input_.selected_ || input_.active_light_ >= 0);
    CancelPointer();
    if (const auto events = events_.lock(); events && publish) {
        events->Publish(change);
    }
    return true;
}

/**
 * @brief Accumulate exact transformed component positions without sorting duplicate vertices.
 * @param all Frame every displayed root even in edit mode.
 * @return Finite world bounds for this document or no value on a stale or empty selection.
 */
std::optional<std::array<std::array<float, 3>, 2>> DashboardRenderer::FrameBounds(bool all) {
    if (input_.busy_ || press_ || light_motion_ || cut_pressed_ || brushing_ || numeric_ ||
        transformer_->Active() != Nerion::ControlHandle::NONE ||
        (haft_ && haft_->Active() != Nerion::ControlHandle::NONE)) {
        return {};
    }
    glm::vec3  low(std::numeric_limits<float>::infinity()), high(-low);
    const auto include = [&](glm::vec3 p) {
        low  = glm::min(low, p);
        high = glm::max(high, p);
    };
    if (input_.rig_ && unsigned(input_.active_) < entries_.size()) {
        if (rig_drag_ || rig_box_ || rig_modal_) {
            return {};
        }
        const auto& entry = entries_[input_.active_];
        if (!entry.root_) {
            return {};
        }
        const auto& rig = *input_.rig_;
        if (all || rig.hidden_ || rig.Sequence() || rig.bones_.empty()) {
            const auto box = entry.Bounds();
            include(box[0]);
            include(box[1]);
        } else {
            const auto world = Nerion::Detail::LocalTransform(*entry.root_) * entry.residual_;
            const auto point = [&](glm::vec3 p) { include(glm::vec3(world * glm::vec4(p, 1))); };
            for (int i : rig.selected_) {
                if (unsigned(i) >= rig.bones_.size()) {
                    continue;
                }
                const auto& bone = rig.bones_[i];
                point(bone.head_);
                point(bone.tail_);
                if (bone.goal_) {
                    point(*bone.goal_);
                }
                if (bone.pole_) {
                    point(*bone.pole_);
                }
            }
            // Leave room for the silhouette and screen-sized drag handles on a close-up.
            const auto margin = glm::vec3(.34f * glm::length(high - low));
            low -= margin;
            high += margin;
        }
    } else if (!all && input_.active_light_ >= 0 &&
        std::size_t(input_.active_light_) < input_.lighting_.lamps_.size()) {
        const auto& lamp = input_.lighting_.lamps_[input_.active_light_];
        if (lamp.hidden_) {
            return {};
        }
        if (std::size_t(input_.active_light_) >= light_guides_.size()) {
            return {};
        }
        const auto bounds = light_guides_[input_.active_light_]->WorldBounds();
        include(bounds[0]);
        include(bounds[1]);
    } else if (input_.surface_ && input_.surface_source_ && !all &&
               (input_.surface_->Selected() || input_.surface_->curve_ || !input_.surface_->curve_group_.empty()) &&
               !input_.surface_->op_.plane_ && !input_.surface_->op_.CurveEdit()) {
        const auto& entry = entries_.at(input_.active_);
        if (!entry.root_ || !entry.root_->visible_) return {};
        const auto world = Nerion::Detail::LocalTransform(*entry.root_) * entry.residual_;
        const auto point = [&](glm::vec3 p) { include(glm::vec3(world * glm::vec4(p, 1))); };
        const auto& op = input_.surface_->op_;
        const auto& source = *input_.surface_source_;
        for (auto id : input_.surface_->curve_group_) {
            for (auto p : source.surface_->curves_.at(id)) point(p);
        }
        if (const auto& controls = input_.surface_->curve_) {
            for (auto p : source.surface_->curves_.at(controls->id_)) point(p);
            if (input_.surface_->Allows(SurfaceDomain::POINT)) {
                for (auto p : controls->poles_) point(p);
            }
        }
        for (auto id : op.ids_) {
            if (op.source_ == ExtrudeSource::PROFILE) {
                const auto& region = source.surface_->Regions()[id];
                for (auto uv : region.outline_) point(region.plane_.Point(uv) - source.surface_->origin_);
                continue;
            }
            if (op.FromCurve()) {
                for (auto p : source.surface_->curves_.at(id)) point(p);
                continue;
            }
            const auto& piece = source.surface_->pieces_.at(op.domain_ == SurfaceDomain::BODY ? id : op.piece_);
            if (op.domain_ == SurfaceDomain::POINT) point(piece.points_.at(id));
            else if (op.domain_ == SurfaceDomain::EDGE) {
                for (auto p : piece.edges_.at(id)) point(p);
            } else {
                for (size_t j = 0; j < piece.triangle_faces_.size(); ++j) {
                    if (op.domain_ == SurfaceDomain::FACE && piece.triangle_faces_[j] != id) continue;
                    for (auto v : source.cage_->Face(piece.first_ + j)) point(source.cage_->points_[v]);
                }
            }
        }
    } else if (input_.edit_ && !all) {
        if (input_.parts_.empty()) {
            return {};
        }
        const auto cage = CageFor(input_.active_);
        if (!cage || !entries_[input_.active_].root_->visible_) {
            return {};
        }
        const auto& entry = entries_[input_.active_];
        const auto  world = Nerion::Detail::LocalTransform(*entry.root_) * entry.residual_;
        const auto  point = [&](std::uint64_t i) {
            if (i < cage->points_.size()) {
                include(glm::vec3(world * glm::vec4(cage->points_[i], 1)));
            }
        };
        for (const auto id : input_.parts_) {
            if (input_.domain_ == 2) {
                if (!cage->offsets_.empty() && id < cage->offsets_.size() - 1) {
                    for (const auto i : cage->Face(id)) {
                        point(i);
                    }
                }
            } else if (input_.domain_ == 1) {
                point(id >> 32);
                point(static_cast<std::uint32_t>(id));
            } else {
                point(id);
            }
        }
    } else {
        const auto includeRoot = [&](const Entry& entry) {
            if (entry.root_ && entry.root_->visible_) {
                const auto box = entry.Bounds();
                include(box[0]);
                include(box[1]);
            }
        };
        if (all) {
            for (const auto& entry : entries_) {
                includeRoot(entry);
            }
        } else {
            for (const int index : input_.selection_) {
                if (index >= 0 && std::size_t(index) < entries_.size()) {
                    includeRoot(entries_[index]);
                }
            }
        }
    }
    for (int axis = 0; axis < 3; ++axis) {
        if (!std::isfinite(low[axis]) || !std::isfinite(high[axis]) || low[axis] > high[axis]) {
            return {};
        }
    }
    const auto half = .5f * high - .5f * low;
    framed_depth_   = std::hypot(half.x, half.y, half.z);
    return std::array{
        std::array{ low.x,  low.y,  low.z},
        std::array{high.x, high.y, high.z}
    };
}

/**
 * @brief Reproject the cached local box through its complete affine basis.
 * @return Axis-aligned world minimum and maximum.
 */
std::array<glm::vec3, 2> DashboardRenderer::Entry::Bounds() const {
    const auto box = WorldBox();
    return {box.center_ - box.half_, box.center_ + box.half_};
}

/**
 * @brief Preserve the center projection order used by marquee selection under shear.
 * @return Unpadded bounds for inspector and picking queries.
 */
PickBox DashboardRenderer::Entry::WorldBox() const {
    const auto root   = Nerion::Detail::LocalTransform(*root_);
    const auto matrix = root * residual_;
    const auto center = glm::vec3{root * (residual_ * glm::vec4{center_, 1})};
    glm::vec3  half{};
    for (int i = 0; i < 3; ++i) {
        half += glm::abs(glm::vec3{matrix[i]}) * (.5f * extents_[i]);
    }
    return {root_.get(), center, half, version_ && version_->rig_};
}

/**
 * @brief Join all world updates before testing rays or marquee centers.
 * @return The per-window index, valid until the next scene mutation.
 */
ObjectPicker& DashboardRenderer::Picker() const {
    picker_.Prepare(entries_.size(), [this](std::size_t i) { return entries_[i].WorldBox(); });
    return picker_;
}

/**
 * @brief Resolve the nearest visible surface along the current off-center camera ray.
 * @param point Canvas-local pointer.
 * @param size Canvas dimensions in logical points.
 * @return World anchor, empty for background.
 */
Ruler::Hit DashboardRenderer::SurfaceHit(SkPoint point, SkSize size) const {
    if (!camera_ || input_.busy_ || size.isEmpty() ||
        !SkRect::MakeSize(size).contains(point.x(), point.y())) {
        return {};
    }
    Nerion::Raycaster ray;
    ray.visible_only_ = true;
    ray.SetFromCamera(
        {2 * point.x() / size.width() - 1, 1 - 2 * point.y() / size.height()},
        *camera_,
        Nerion::PixelSize{int(std::round(size.width())), int(std::round(size.height()))});
    if (const auto hit = Picker().Nearest(ray)) {
        const auto& p = hit->second.point_;
        return Ruler::Point{p.x_, p.y_, p.z_};
    }
    return {};
}

/**
 * @brief Keep the measurement attached to its world position during navigation.
 * @param point A picked world point or a missing endpoint.
 * @param size Logical viewport dimensions.
 * @return Screen anchor when between the active clipping planes.
 */
std::optional<SkPoint> DashboardRenderer::ProjectAnchor(const Ruler::Hit& point, SkSize size)
    const {
    if (!point || !camera_ || size.isEmpty()) {
        return {};
    }
    const Nerion::Detail::CameraViewport view{
        *camera_, size.width() / size.height(), {size.width(), size.height()}
    };
    const auto&     eye = view.pose_.eye_;
    const glm::vec3 world{(*point)[0], (*point)[1], (*point)[2]};
    const auto      p = glm::transpose(Nerion::Detail::CameraAxes(view.pose_)) *
                   (world - glm::vec3{eye.x_, eye.y_, eye.z_});
    if (p.z < view.near_ || p.z > view.far_) {
        return {};
    }
    const auto [left, right, bottom, top] = view.bounds_;
    const float ratio                     = view.orthographic_ ? 1.f : view.near_ / p.z;
    return SkPoint::Make(
        (p.x * ratio - left) * size.width() / (right - left),
        (top - p.y * ratio) * size.height() / (top - bottom));
}

/**
 * @brief Project one bounding box center per eligible root through the live lens.
 * @param size Logical canvas dimensions.
 * @return Visible, unlocked roots whose center lies in or on the rectangle.
 */
std::vector<int> DashboardRenderer::BoxHits(SkSize size) const {
    const Nerion::Detail::CameraViewport view{
        *camera_, size.width() / size.height(), {size.width(), size.height()}
    };
    return Picker().Box(
        view,
        {marquee_.left(), marquee_.top(), marquee_.right(), marquee_.bottom()},
        [this](int i) {
            return std::size_t(i) < input_.objects_.size() && !input_.objects_[i].hidden_ &&
                   !input_.objects_[i].locked_;
        });
}

}
