/**
 * @file v.cc
 * @brief Coordinate mode transitions on the native display clock.
 */

#include "v.h"
#include "../tool-rail/m.h"
#include "../render-properties/m.h"
#include "../brush-rail/m.h"

namespace XOS::Sr3d::Detail {

namespace {

/**
 * @brief Start a compositor-only transition from an offset into the final layout.
 * @param element Mounted target, or null for an empty slot.
 * @param x Horizontal offset in points.
 * @param y Vertical offset in points.
 * @param duration Duration in milliseconds.
 * @param delay Stagger relative to the header.
 * @param scale Optional initial scale about the center.
 * @param opacity Starting opacity for a new or persistent surface.
 */
void Enter(
    const std::shared_ptr<UI::Element>& element,
    float                               x,
    float                               y,
    int                                 duration,
    int                                 delay,
    float                               scale   = 1,
    float                               opacity = .12f) {
    if (!element) {
        return;
    }

    /*
     * The track belongs to the target. Detaching a mode cancels its pending
     * delays without scheduling callbacks against a replacement subtree.
     */
    auto pose = SkMatrix::Scale(scale, scale);
    pose.setTranslateX(x);
    pose.setTranslateY(y);
    element->SetTransform(pose);
    element->SetOpacity(opacity);
    const auto curve  = UI::Easing::CubicBezier(.18, .72, .24, 1).value_or(UI::Easing::EaseOut());
    const auto handle = element->Animate()
                            .Opacity(1)
                            .Move(0, 0)
                            .Scale(1)
                            .Duration(duration)
                            .Delay(delay)
                            .Ease(curve)
                            .Play();
    if (!handle) {
        element->SetOpacity(1);
        element->SetTransform(SkMatrix::I());
    }
}

}

/**
 * @brief Animate only incoming, already mounted workspace slots.
 * @param root Surface containing the current mode.
 * @param state Incoming workflow snapshot.
 * @param before Previous workflow snapshot.
 */
void PlayMotion(UI::ElementGroup& root, const State& state, const State& before) {
    if (!state.animate_) {
        return;
    }
    if (state.menu_ != Menu::NONE && state.menu_ != before.menu_) {
        Enter(root.FindViewById("menu"), 0, -3, 130, 0, .99f);
        return;
    }

    /*
     * Anchor the document and scene tree. Tools arrive from their own edges.
     * A property edit must never restart the workspace transition.
     */
    const bool mode = before.mode_ != state.mode_ || before.RepairActive() != state.RepairActive();
    const bool page = before.page_ != state.page_;
    if (!mode && !page && state.ObjectViewport()) {
        if (state.physics_pinned_ != before.physics_pinned_) {
            Enter(root.FindViewById("properties"), 0, state.physics_pinned_ ? 8 : -6, 175, 0, 1, .52f);
        }
    }
    if (mode || page) {
        Enter(root.FindViewById("context-tools"), 0, 0, 115, 0, 1, .65f);
        if (mode) {
            Enter(root.FindViewById("tool-strip"), 0, 3, 140, 0, 1, .65f);
        }
        Enter(root.FindViewById("properties"), 0, 5, 160, 0, 1, .6f);
        Enter(root.FindViewById("primary-action"), 0, 0, 135, 0, 1, .65f);
        Enter(root.FindViewById("mode-overlay"), 0, 2, 135, 0, 1, .7f);
        Enter(root.FindViewById("repair-guide"), 0, 4, 160, 0, 1, .6f);
    } else if (state.SurfaceEditing() && state.surface_.engaged_ &&
               (!before.surface_.engaged_ || before.surface_.op_.tool_ != state.surface_.op_.tool_)) {
        Enter(root.FindViewById("mode-overlay"), 0, 6, 150, 0, .992f);
    } else if (state.mode_ == Mode::OBJECT &&
               (state.object_remesh_ != before.object_remesh_ ||
                state.remesh_settings_.voxel_ != before.remesh_settings_.voxel_ ||
                (state.object_remesh_ && state.mesh_busy_ != before.mesh_busy_))) {
        Enter(root.FindViewById("remesh-body"), 0, 3, 145, 0, 1, .6f);
    } else if (state.RepairActive() &&
               (before.auditing_ != state.auditing_ || before.preview_ != state.preview_ ||
                before.repair_applied_ != state.repair_applied_)) {
        // Keep the same camera and action positions when switching the comparison side.
        Enter(root.FindViewById("repair-compare"), 0, -5, 165, 0, 1, .55f);
        Enter(root.FindViewById("primary-action"), 0, 0, 130, 0, 1, .64f);
        Enter(root.FindViewById("repair-guide"), 0, 4, 155, 0, 1, .60f);
    } else if (state.mode_ == Mode::RENDER) {
        // One transition for the incoming list. The scene, engine and footer stay fixed.
        const auto pane = CurrentRenderPane(state);
        if (pane != CurrentRenderPane(before)) {
            Enter(root.FindViewById("properties"), 0, 5, 160, 0, 1, .65f);
        } else if (pane == RenderPane::LIGHT && before.active_light_ != state.active_light_) {
            Enter(root.FindViewById("light-settings"), 0, 3, 135, 0, 1, .75f);
        } else if (pane == RenderPane::MATERIAL &&
                   (before.active_ != state.active_ ||
                    before.Surface().kind_ != state.Surface().kind_ ||
                    before.Surface().preset_ != state.Surface().preset_)) {
            Enter(root.FindViewById("finish-parameters"), 0, 3, 135, 0, 1, .75f);
        }
        if (before.tier_ != state.tier_) {
            const auto id = state.tier_ == RenderTier::TRACE  ? "tip-@traceSettings"
                            : state.tier_ == RenderTier::HIGH ? "tip-@renderHigh"
                                                              : "tip-@renderNormal";
            Enter(root.FindViewById(id), 0, 0, 135, 0, 1, .7f);
        }
    } else if (
        state.mode_ == Mode::SCULPT &&
        (bool(state.preview_) != bool(before.preview_) || state.remesh_ != before.remesh_)) {
        Enter(root.FindViewById("context-tools"), 0, 0, 135, 0);
        Enter(root.FindViewById("properties"), 0, 7, 180, 0);
        Enter(root.FindViewById("primary-action"), 0, 4, 150, 15);
    } else if (state.mode_ == Mode::SCULPT && before.brush_ != state.brush_) {
        const int  from = BrushSlot(before.brush_);
        const int  to   = BrushSlot(state.brush_);
        const bool near = std::abs(from - to) == 1;
        const auto dy   = near ? BrushTop(from) - BrushTop(to) : 0.f;
        Enter(root.FindViewById("brush-active"), 0, dy, 120, 0, near ? 1.f : .93f, .74f);
    } else if (state.mode_ == Mode::EDIT) {
        if (before.handle_tool_ != state.handle_tool_) {
            Enter(root.FindViewById("handle-guide"), 0, 3, 150, 0);
            Enter(root.FindViewById("handle-settings"), 0, 4, 150, 0, 1, .6f);
        } else if (before.bevel_segments_ != state.bevel_segments_) {
            Enter(root.FindViewById("profile-count"), 0, 1, 105, 0, 1, .77f);
        }
        const int from = before.handle_tool_ == MeshHandle::KNIFE ? 3 : before.selection_;
        const int to = state.handle_tool_ == MeshHandle::KNIFE ? 3 : state.selection_;
        if (from != to) {
            if (const auto indicator = root.FindViewById("edit-active")) {
                indicator->SetTransform(
                    SkMatrix::Translate(32.f * (from - to), 0));
                if (!indicator->Animate()
                         .Move(0, 0)
                         .Duration(105)
                         .Ease(UI::Easing::CubicBezier(.2, .75, .22, 1)
                                   .value_or(UI::Easing::EaseOut()))
                         .Play()) {
                    indicator->SetTransform(SkMatrix::I());
                }
            }
        }
        if (state.Mirroring() && before.Mirroring() && before.axis_ != state.axis_) {
            Enter(root.FindViewById("mirror-axis-" + std::to_string(state.axis_)),
                  0, 0, 90, 0, 1, .76f);
        }
        if (before.operation_ != state.operation_ ||
            (!state.Mirroring() && from != to) ||
            before.objects_[before.active_].generator_ !=
                state.objects_[state.active_].generator_) {
            const bool  domain = from != to;
            const float x      = domain ? 0.f : state.operation_ > before.operation_ ? 3.f : -3.f;
            Enter(root.FindViewById("edit-quick"), x, 0, 105, 0, 1, .64f);
            if (domain) {
                Enter(root.FindViewById("edit-domain"), 0, 2, 125, 0, 1, .65f);
            }
        }
        if (before.parts_.size() != state.parts_.size()) {
            Enter(root.FindViewById("edit-count"), 0, 0, 100, 0, 1, .68f);
        }
        const auto& previous = before.objects_[before.active_].version_;
        const auto& current  = state.objects_[state.active_].version_;
        if ((previous ? previous->level_ : 0) != (current ? current->level_ : 0)) {
            Enter(root.FindViewById("edit-preview"), 0, 3, 155, 0, 1, .65f);
        }
    } else if (before.tab_ != state.tab_ || before.selection_ != state.selection_) {
        Enter(root.FindViewById("properties"), 0, 9, 190, 0);
    }
    if (!mode && !page && (state.mode_ == Mode::OBJECT || state.mode_ == Mode::EDIT)) {
        const int from = ActiveRailRow(before);
        const int to   = ActiveRailRow(state);
        if (to >= 0 && from != to) {
            const float delta =
                from < 0 ? 0.f : std::clamp(from - to, -2, 2) * (kRailSize + kRailGap);
            Enter(root.FindViewById("tool-active"), 0, delta, 145, 0, 1, .72f);
        }
        if (before.snap_mm_ != state.snap_mm_) {
            Enter(root.FindViewById("snap-mm"), 0, 0, 120, 0, .94f, .86f);
        }
    }
    if (!mode && state.mode_ == Mode::SCULPT) {
        if (state.brush_ != before.brush_ || state.mask_shape_ != before.mask_shape_) {
            Enter(
                root.FindViewById(state.brush_ == 37 ? "sculpt-mask" : "brush-settings"),
                0,
                4,
                140,
                0,
                1,
                .78f);
        }
        const auto changed = before.symmetry_ ^ state.symmetry_;
        for (int axis = 0; axis < 3; ++axis) {
            if (changed & (1 << axis)) {
                Enter(root.FindViewById("mirror-" + std::to_string(axis)), 0, 0, 110, 0, 1, .72f);
            }
        }
        if (before.brush_ != state.brush_) {
            const auto current = state.brush_ == 37   ? "quick-mask"
                                 : state.brush_ == 38 ? "quick-group"
                                 : state.PaintBrush() ? "quick-paint"
                                                      : nullptr;
            if (current) {
                Enter(root.FindViewById(current), 0, 0, 125, 0, .94f, .82f);
            }
        }
    }
    if (state.page_ == Page::INSPECT) {
        if (page) {
            Enter(root.FindViewById("defect-map"), 0, 0, 330, 32);
            for (int i = 0; i < 4; ++i) {
                Enter(root.FindViewById("pin-" + std::to_string(i)), 0, 5, 210, 60 + 36 * i, .78f);
            }
        } else if (before.issue_ != state.issue_) {
            Enter(root.FindViewById("pin-" + std::to_string(state.issue_)), 0, 0, 220, 0, 1.22f);
            Enter(root.FindViewById("defect-name"), 0, 4, 170, 0);
        }
    }
    if (state.page_ == Page::COMPARE && (page || before.compare_detail_ != state.compare_detail_)) {
        Enter(root.FindViewById("patch-result"), 0, 0, 340, 75);
        Enter(root.FindViewById("pair-labels"), 0, 8, 220, 34);
    }
    if (before.auditing_ && !state.auditing_ && state.report_) {
        Enter(root.FindViewById("check-edges"), 0, 4, 170, 0, 1, .55f);
        Enter(root.FindViewById("check-holes"), 0, 4, 170, 35, 1, .55f);
        Enter(root.FindViewById("check-intersections"), 0, 4, 170, 70, 1, .55f);
    }
    if (!before.repaired_ && state.repaired_) {
        Enter(root.FindViewById("check-edges"), 0, 6, 195, 95);
        Enter(root.FindViewById("check-holes"), 0, 6, 195, 145);
        Enter(root.FindViewById("check-intersections"), 0, 6, 195, 195);
        Enter(root.FindViewById("inspect"), 0, 6, 200, 235);
    }
}

}
