/**
 * @file trim-geometry.cc
 * @brief Evaluates shared spatial edges and directed face trims without sampling display meshes.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "trim-geometry.h"

#include "patch-shell.h"
#include "periodic-turn.h"
#include "wall-trim.h"

#include <algorithm>
#include <cmath>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

/**
 * @brief Resolves an edge position from its curve or its two exact straight endpoints.
 * @param edge Shell edge index.
 * @param fraction Fraction of the increasing native parameter range.
 * @return Spatial position unless the reference or parameter is invalid.
 */
std::optional<glm::dvec3> Boundary::EdgePoint(std::size_t edge, double fraction) const noexcept {
    if (edge >= edges_.size() || !(fraction >= 0. && fraction <= 1.)) {
        return {};
    }
    const auto e = edges_[edge];
    if (e.x >= uses_.size() || e.y >= uses_.size()) {
        return {};
    }
    const auto a = uses_[e.x].vertex_, b = uses_[e.y].vertex_;
    if (a >= vertices_.size() || b >= vertices_.size()) {
        return {};
    }
    if (geometry_) {
        if (edge >= geometry_->curves_.size()) {
            return {};
        }
        if (const auto& c = geometry_->curves_[edge]) {
            const auto range = c->Space().Range();
            return c->Point(std::lerp(range.x, range.y, fraction));
        }
    }
    if (seams_ && !seams_->Corners().empty()) {
        if (seams_->Corners().size() != uses_.size() || uses_[e.x].next_ >= uses_.size() ||
            uses_[e.y].next_ >= uses_.size()) {
            return {};
        }
        const auto line = seams_->Line(*this, e);
        if (const auto* span = seams_->Span(e)) {
            return span->Point(line[1] - line[0], fraction);
        }
        return (1. - fraction) * line[0] + fraction * line[1];
    }
    return (1. - fraction) * vertices_[a] + fraction * vertices_[b];
}

/**
 * @brief Evaluates the native trim in the direction of the selected face walk.
 * @param use Index into the directed edge table.
 * @param fraction Fraction along the use, including either endpoint.
 * @return UV pair or no value on invalid input.
 */
std::optional<glm::dvec2> Boundary::TrimPoint(std::size_t use, double fraction) const noexcept {
    if (use >= uses_.size() || !(fraction >= 0. && fraction <= 1.)) {
        return {};
    }
    const auto& u = uses_[use];
    if (u.edge_ >= edges_.size() || u.next_ >= uses_.size() || u.loop_ >= loops_.size()) {
        return {};
    }
    if (!geometry_) {
        return (1. - fraction) * u.uv_ + fraction * uses_[u.next_].uv_;
    }
    const auto  face = loops_[u.loop_].face_;
    const auto& g    = *geometry_;
    if (face >= faces_.size() || face >= g.surfaces_.size() || use >= g.maps_.size() ||
        use >= g.sides_.size() || use >= g.transverse_.size()) {
        return {};
    }
    if (g.turn_ && !g.turn_->Trims().empty()) {
        const auto curves = g.turn_->Trims();
        if (use >= curves.size()) {
            return {};
        }
        const auto range = curves[use].Space().Range();
        if (const auto p = curves[use].Point(std::lerp(range.x, range.y, fraction))) {
            return glm::dvec2(*p);
        }
        return {};
    }
    const double f = edges_[u.edge_].x == use ? fraction : 1. - fraction;
    if (const auto* net = std::get_if<Tensor>(g.surfaces_[face].Form())) {
        const auto& map = g.maps_[use];
        if (!map || g.sides_[use] >= 4) {
            return {};
        }
        if (const auto* band = g.Band(face)) {
            if (u.edge_ >= g.curves_.size() || !g.curves_[u.edge_]) {
                return {};
            }
            return band->Point(
                *net,
                g.sides_[use],
                *g.curves_[u.edge_],
                std::lerp(map.nodes_.front().x, map.nodes_.back().x, f));
        }
        const auto s = map.Value(std::lerp(map.nodes_.front().x, map.nodes_.back().x, f));
        if (!s) {
            return {};
        }
        auto       uv    = Detail::SideUV(*net, g.sides_[use], *s);
        const auto fixed = g.sides_[use] < 2 ? 1 : 0;
        uv[fixed] = Detail::Transverse(net->basis_[1 - fixed].Range(), g.transverse_[use], *s);
        return uv;
    }
    const auto point = EdgePoint(u.edge_, f);
    if (!point) {
        return {};
    }
    if (const auto* wall = std::get_if<AxialForm>(g.surfaces_[face].Form())) {
        return Detail::WallUV(*wall, *point, g.sides_[use]);
    }
    const auto* plane = std::get_if<PlaneForm>(g.surfaces_[face].Form());
    if (!plane) {
        return {};
    }
    const auto delta = *point - plane->origin_;
    return glm::dvec2{glm::dot(delta, plane->du_), glm::dot(delta, plane->dv_)};
}

/**
 * @brief Uses the precise native surface behind a face, including nonplanar supports.
 * @param face Shell face index.
 * @param uv Native coordinates.
 * @return Model position or no value for invalid coordinates.
 */
std::optional<glm::dvec3> Boundary::FacePoint(std::size_t face, glm::dvec2 uv) const noexcept {
    if (face >= faces_.size() || !std::isfinite(uv.x) || !std::isfinite(uv.y)) {
        return {};
    }
    if (geometry_) {
        if (face >= geometry_->surfaces_.size()) {
            return {};
        }
        return geometry_->surfaces_[face].Point(uv.x, uv.y);
    }
    const auto& p      = faces_[face].plane_;
    const auto  result = p.origin_ + uv.x * p.du_ + uv.y * p.dv_;
    if (!std::isfinite(glm::length(result))) {
        return {};
    }
    return result;
}

}
