/**
 * @file sculpt.cc
 * @brief Translate dashboard drags into model-local camera rays and brush footprints.
 */
#include "renderer.h"
#include "app/sr3d/event/sculpt.h"
#include "components/nerion/scene/camera/viewport.h"
#include "components/nerion/scene/camera/axes.h"
#include "components/nerion/scene/query/raycaster.h"
#include "app/sr3d/model/mesh-version.h"
#include "components/nerion/scene/object-transform.h"
#include "components/nerion/scene/group.h"
#include <algorithm>
#include <cmath>
#include <glm/geometric.hpp>
#include <glm/matrix.hpp>

namespace XOS::Sr3d::Detail {

void DashboardRenderer::AcquireProbe() {
    if (probe_ || !input_.symmetry_ || input_.active_ < 0 ||
        size_t(input_.active_) >= entries_.size() ||
        size_t(input_.active_) >= input_.objects_.size()) {
        return;
    }
    const auto& entry = entries_[input_.active_];
    const auto& row   = input_.objects_.at(input_.active_);
    const auto& cage  = row.version_ ? row.version_->cage_ : entry.cage_;
    if (cage &&
        (row.triangles_ >= kSculptProbeThreshold || (row.version_ && row.version_->level_))) {
        if (auto bus = events_.lock()) {
            bus->Publish(ReadSculptProbe{
                cage, row.version_, [this](auto probe) { probe_ = std::move(probe); }});
        }
    }
}

/** @brief Use only the active surface. A pick is shared by every mirror combination. */
BrushGuides DashboardRenderer::Guides(SkPoint point, SkSize size) {
    if (!input_.symmetry_ || !BrushRadius() || !camera_ || size.isEmpty() || input_.active_ < 0 ||
        size_t(input_.active_) >= entries_.size()) {
        return {};
    }
    const auto& entry = entries_[input_.active_];
    const auto& row   = input_.objects_.at(input_.active_);
    if (!brushing_) {
        AcquireProbe();
    }
    const auto world   = glm::dmat4(Nerion::Detail::LocalTransform(*entry.root_) * entry.residual_);
    const auto inverse = glm::inverse(world);
    const Nerion::Detail::CameraViewport view{
        *camera_, size.width() / size.height(), {size.width(), size.height()}
    };
    const auto&      eye = view.pose_.eye_;
    const glm::dvec3 origin{eye.x_, eye.y_, eye.z_};
    const auto       axes   = glm::dmat3(Nerion::Detail::CameraAxes(view.pose_));
    const auto [l, r, b, t] = view.bounds_;
    glm::dvec3 local;
    if (probe_) {
        const auto offset =
            axes *
            glm::dvec3(
                l + (r - l) * point.x() / size.width(), t + (b - t) * point.y() / size.height(), 0);
        SculptRay ray;
        ray.origin_ =
            inverse * glm::dvec4(origin + (view.orthographic_ ? offset : glm::dvec3(0)), 1);
        ray.direction_ = glm::dmat3(inverse) *
                         (view.orthographic_ ? axes[2] : axes[2] * double(view.near_) + offset);
        const auto hit = probe_(ray);
        if (!hit) {
            return {};
        }
        local = *hit;
    } else {
        // Before a dense asset is indexed never scan millions of unpartitioned triangles on the UI
        // thread.
        if (row.triangles_ >= 500000 && (!entry.version_ || !entry.version_->tiles_)) {
            return {};
        }
        Nerion::Raycaster ray;
        ray.visible_only_ = true;
        ray.SetFromCamera(
            {2 * point.x() / size.width() - 1, 1 - 2 * point.y() / size.height()},
            *camera_,
            Nerion::PixelSize{int(std::round(size.width())), int(std::round(size.height()))});
        const auto hits = ray.IntersectObject(*entry.root_);
        if (hits.empty()) {
            return {};
        }
        const auto& hit = hits.front().point_;
        local           = inverse * glm::dvec4(hit.x_, hit.y_, hit.z_, 1);
    }
    return BrushGuides::Reflect(
        input_.symmetry_, local, PressureRadius(), !view.orthographic_, [&](glm::dvec3 q) {
            const auto p = glm::transpose(axes) * (glm::dvec3(world * glm::dvec4(q, 1)) - origin);
            if (p.z < view.near_ || p.z > view.far_) {
                return glm::vec3(0);
            }
            const auto ratio = view.orthographic_ ? 1. : view.near_ / p.z;
            return glm::vec3(
                (p.x * ratio - l) * size.width() / (r - l),
                (t - p.y * ratio) * size.height() / (t - b),
                p.z);
        });
}

bool DashboardRenderer::SculptGesture(const UI::PointerEvent& event, SkSize size) {
    using Type     = UI::PointerEvent::Type;
    using Phase    = SculptInput::Phase;
    const auto bus = events_.lock();
    if (!bus || !BrushRadius() || !camera_ || size.isEmpty()) {
        return false;
    }
    if (event.type_ == Type::CANCEL || (brushing_ && event.type_ == Type::DOWN &&
                                        event.button_ == UI::PointerEvent::Button::SECONDARY)) {
        if (!brushing_) {
            return false;
        }
        brushing_ = false;
        contour_  = {};
        bus->Publish(SculptInput{Phase::CANCEL});
        return true;
    }
    if (brushing_ &&
        (event.type_ == Type::DOWN || event.type_ == Type::SCROLL ||
         (event.type_ == Type::UP && event.button_ != UI::PointerEvent::Button::PRIMARY))) {
        return true;
    }
    /*
     * Sculpt owns primary contact on a brushable mesh. Control reverses the
     * stroke on every platform. Keep Command as the native macOS alternative.
     */
    const bool reverse = event.control_ || event.toggle_selection_;
    if (event.type_ == Type::DOWN && event.button_ == UI::PointerEvent::Button::PRIMARY) {
        if (Shaping() && !event.extend_selection_) {
            const auto& entry = entries_.at(input_.active_);
            const auto  world = Nerion::Detail::LocalTransform(*entry.root_) * entry.residual_;
            mask_camera_      = {
                ClipTransform(size) * world, {size.width(), size.height()},
                   input_.mask_through_
            };
            brushing_ = true;
            contour_  = {
                MaskShape(input_.mask_shape_), input_.invert_ != reverse, {}};
            contour_.Extend({event.x_, event.y_});
            bus->Publish(SculptInput{
                .phase_ = Phase::BEGIN, .invert_ = reverse, .projected_ = true});
            return true;
        }
        AcquireProbe();
        brushing_     = true;
        brush_center_ = {event.x_, event.y_};
        twisting_     = false;
    }
    if (!brushing_ || event.type_ == Type::SCROLL) {
        return false;
    }
    if (Shaping()) {
        contour_.Extend({event.x_, event.y_});
        if (event.type_ == Type::UP) {
            auto mask =
                std::make_shared<const ProjectedMask>(contour_, mask_camera_, input_.symmetry_);
            contour_  = {};
            brushing_ = false;
            bus->Publish(
                SculptInput{.phase_ = Phase::END, .projected_ = true, .region_ = std::move(mask)});
        }
        return true;
    }
    const float force = std::isfinite(event.pressure_) ? std::clamp(event.pressure_, .01f, 1.f) : 1.f;
    const bool twist = !event.extend_selection_ &&
                       size_t(input_.brush_index_) < kBrushes.size() &&
                       kBrushes[input_.brush_index_] == SculptTool::TWIST;
    if (event.type_ != Type::UP) {
        if (twist && (!twisting_ || dial_inverse_ != reverse)) {
            // Use the previous filtered contact as the modifier segment's anchor.
            brush_anchor_ = brush_center_;
            dial_         = {};
            dial_inverse_ = reverse;
        }
        twisting_ = twist;
    }
    /*
     * Filter in logical pixels before generating rays. Keep the tablet's
     * pressure samples for the engine's distance-based interpolation.
     */
    const glm::dvec2 cursor{event.x_, event.y_};
    if (event.type_ == Type::DOWN) {
        brush_filter_.Reset(cursor);
    } else {
        const auto point = brush_filter_.Move(cursor, input_.stabilizer_);
        brush_center_ = {static_cast<float>(point.x), static_cast<float>(point.y)};
    }
    if (event.type_ != Type::UP) {
        pressure_ = force;
    }
    const Nerion::Detail::CameraViewport view{
        *camera_, size.width() / size.height(), {size.width(), size.height()}
    };
    const auto& entry = entries_.at(input_.active_);
    const auto  local =
        glm::inverse(glm::dmat4(Nerion::Detail::LocalTransform(*entry.root_) * entry.residual_));
    const auto vec          = [](Nerion::Vec3 p) { return glm::dvec3(p.x_, p.y_, p.z_); };
    const auto forward      = glm::normalize(vec(view.pose_.forward_));
    const auto right        = glm::normalize(glm::cross(forward, vec(view.pose_.up_)));
    const auto up           = glm::cross(right, forward);
    const auto [l, r, b, t] = view.bounds_;
    const auto offset       = right * double(l + (r - l) * brush_center_.x() / size.width()) +
                        up * double(t + (b - t) * brush_center_.y() / size.height());
    SculptRay ray;
    ray.pressure_    = pressure_;
    ray.pixels_      = BrushRadius();
    if (twisting_) {
        // Integrate before the worker queue drops intermediate previews.
        const auto delta = brush_center_ - brush_anchor_;
        ray.twist_       = dial_.Move(delta.x(), -delta.y(), 5.);
    }
    ray.perspective_ = !view.orthographic_;
    ray.origin_ =
        local *
        glm::dvec4(vec(view.pose_.eye_) + (view.orthographic_ ? offset : glm::dvec3(0.)), 1.);
    ray.direction_ =
        glm::dmat3(local) * (view.orthographic_ ? forward : forward * double(view.near_) + offset);
    ray.offset_      = glm::dmat3(local) * right * double((r - l) * BrushRadius() / size.width());
    const auto phase = event.type_ == Type::DOWN ? Phase::BEGIN
                       : event.type_ == Type::UP ? Phase::END
                                                 : Phase::MOVE;
    if (phase == Phase::END) {
        brushing_ = false;
    }
    bus->Publish(SculptInput{
        phase, ray, event.extend_selection_, reverse, {event.x_, event.y_}
    });
    return true;
}
}
