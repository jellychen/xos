/**
 * @file knife.cc
 * @brief Manage a transient screen-space knife guide for one dashboard.
 */
#include "renderer.h"
#include "app/sr3d/event/knife-control.h"
#include "app/sr3d/model/pick-view.h"
#include "components/nerion/scene/group.h"
#include "components/nerion/scene/object-transform.h"
#include <glm/geometric.hpp>

namespace XOS::Sr3d::Detail {
namespace {
using Stroke = TS::Surface::KnifeOps::Stroke;
}

void DashboardRenderer::BindKnife(const std::shared_ptr<WindowEvents>& events) {
    knife_subscription_ = events->Subscribe<KnifeControl>([this](const KnifeControl& event) {
        if (!input_.edit_ || input_.handle_tool_ != MeshHandle::KNIFE || input_.busy_ ||
            !camera_ || knife_points_.empty()) {
            return;
        }
        if (!event.output_) {
            knife_points_.pop_back();
            if (knife_points_.empty()) knife_plane_.reset();
            knife_drag_ = false;
            knife_snap_ = 0;
            DrawKnife({});
            return;
        }
        const auto& entry = entries_.at(input_.active_);
        auto& stroke = *event.output_;
        stroke.local_to_clip_ = glm::dmat4(ClipTransform(knife_size_)) *
            glm::dmat4(Nerion::Detail::LocalTransform(*entry.root_) * entry.residual_);
        stroke.viewport_ = {knife_size_.width(), knife_size_.height()};
        if (input_.knife_shape_) {
            if (knife_points_.size() != 2 || !knife_plane_) return;
            stroke = knife_plane_->Contour(knife_points_[1], input_.segments_);
        } else {
            stroke.points_ = knife_points_;
        }
        stroke.perspective_ = !camera_->IsOrthographic();
        stroke.through_ = input_.pick_through_;
    });
}

void DashboardRenderer::KnifePointer(SkPoint cursor, SkSize size, bool place, bool release) {
    if (input_.locked_) {
        return;
    }
    const bool radial = input_.knife_shape_ != 0;
    if (radial && knife_points_.size() == 2 && !place) return;
    // Measure drag intent from the real press, independent of a snapped center.
    if (radial && knife_drag_ && !place &&
        glm::distance(knife_press_, glm::vec2(cursor.x(), cursor.y())) < 5.f) {
        if (release) knife_drag_ = false;
        return;
    }
    knife_snap_ = 0;
    knife_size_ = size;
    glm::vec2 point{cursor.x(), cursor.y()};
    if (knife_points_.size() >= 3 && glm::distance(point, knife_points_.front()) <= 8) {
        point = knife_points_.front();
    } else if (!radial || knife_points_.empty()) {
        const auto cage = CageFor(input_.active_);
        const auto pick = Picking(size, input_);
        if (!cage || !pick) {
            return;
        }
        const auto& entry = entries_.at(input_.active_);
        Stroke stroke;
        stroke.local_to_clip_ = glm::dmat4(ClipTransform(size)) *
            glm::dmat4(Nerion::Detail::LocalTransform(*entry.root_) * entry.residual_);
        stroke.viewport_ = {size.width(), size.height()};
        for (int domain : {0, 1}) {
            const auto ids = pick->Select(domain, point);
            if (!ids.empty()) {
                const auto first = static_cast<unsigned>(ids.front());
                const auto last = domain ? static_cast<unsigned>(ids.front() >> 32) : first;
                if (first >= cage->points_.size() || last >= cage->points_.size()) continue;
                knife_snap_ = domain + 1;
                point = stroke.Snap(point, cage->points_.at(first), cage->points_.at(last), 10);
                break;
            }
        }
        if (radial && place) {
            // A snapped center can lie exactly on a silhouette. Use the original
            // triangle for its plane when the edge itself produces no ray hit.
            auto hit = pick->SurfaceHit(point);
            if (!hit) {
                point = {cursor.x(), cursor.y()};
                knife_snap_ = 0;
                hit = pick->SurfaceHit(point);
            }
            if (!hit) return;
            knife_plane_ = TS::Surface::KnifeOps::FacePlane{
                hit->position_, hit->normal_, glm::dmat4(ClipTransform(size)),
                glm::dmat4(Nerion::Detail::LocalTransform(*entry.root_) * entry.residual_),
                stroke.viewport_};
        }
    }
    if (radial) {
        if (place && knife_points_.empty()) {
            knife_points_.push_back(point);
            knife_press_ = {cursor.x(), cursor.y()};
            knife_drag_ = true;
        } else if ((place || release) && !knife_points_.empty() &&
                   glm::distance(point, knife_points_[0]) >= (release ? 5.f : 3.f)) {
            if (!knife_plane_ || knife_plane_->Contour(point, input_.segments_).points_.empty()) {
                knife_drag_ = false;
                return;
            }
            knife_points_.resize(2);
            knife_points_[1] = point;
        }
        if (release) knife_drag_ = false;
        DrawKnife(point);
        return;
    }
    if (place && (knife_points_.empty() || glm::distance(point, knife_points_.back()) >= 1)) {
        if (knife_points_.size() < 4 || knife_points_.front() != knife_points_.back()) {
            knife_points_.push_back(point);
        }
    }
    DrawKnife(point);
}

void DashboardRenderer::DrawKnife(std::optional<glm::vec2> cursor) {
    knife_cursor_ = cursor;
    if (!knife_feedback_) return;
    if (input_.knife_shape_ && !knife_points_.empty()) {
        const auto center = knife_points_.front();
        const auto rim = knife_points_.size() == 2 ? knife_points_[1] : cursor.value_or(center);
        if (!knife_plane_ || glm::distance(center, rim) < 3.f) {
            knife_feedback_({}, center, knife_snap_, center);
        } else {
            const auto contour = knife_plane_->Contour(rim, input_.segments_);
            knife_feedback_(contour.points_, rim, knife_snap_, center);
        }
    } else {
        knife_feedback_(knife_points_, cursor, knife_snap_, {});
    }
}
}
