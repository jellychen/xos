/**
 * @file trim.cc
 * @brief Measures face domains and slices planar and round trims.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "body-query.h"

#include "face-index.h"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

namespace {

/**
 * @brief Recognizes tensor patches bounded by the full natural iso-lines.
 * @param body Body snapshot.
 * @param face Valid face number.
 * @return True only when no sloping or curved trim cuts into the parameter box.
 */
bool FullPatch(const Body& body, std::size_t face) noexcept {
    const auto& g = body.Shell().geometry_;
    if (!g || !g->surfaces_[face].ControlNet() || g->Band(face)) {
        return false;
    }
    const auto& bounds = g->surfaces_[face].Domain().range_;
    const auto& shell  = body.Shell();
    for (const auto& u : body.FaceEdges(face)) {
        const auto     use  = std::size_t(&u - shell.uses_.data());
        const unsigned side = g->sides_[use];
        if (side > 3 || g->transverse_[use] != glm::dvec2((*bounds[side < 2 ? 1 : 0])[side % 2])) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Intersects a polygon with an infinitesimally sided parameter line.
 * @param body Body snapshot.
 * @param face Plane polygon face.
 * @param u Constant first parameter.
 * @param right Selects the side of a coincident edge.
 * @return Ordered crossing ordinates, with multiplicity at vertices.
 */
std::vector<double> Crossings(const Body& body, std::size_t face, double u, bool right) {
    std::vector<double> cuts;
    for (const auto& use : body.FaceEdges(face)) {
        const auto a = use.uv_, b = body.Shell().uses_[use.next_].uv_;
        if (right ? (a.x > u) == (b.x > u) : (a.x < u) == (b.x < u)) {
            continue;
        }
        cuts.push_back(std::lerp(a.y, b.y, (u - a.x) / (b.x - a.x)));
    }
    std::sort(cuts.begin(), cuts.end());
    return cuts;
}

}

/**
 * @brief Reads the trim domain along U and V.
 * @param face Face index in the snapshot.
 * @return Two intervals for a polygon, full tensor patch or round body, absent if unsupported.
 */
std::optional<std::array<glm::dvec2, 2>> BodyQuery::UVBounds(std::size_t face) const noexcept {
    if (!index_ || face >= index_->normals_.size()) {
        return {};
    }
    const auto& body = index_->body_;
    if (!index_->Plane(face)) {
        if (!FullPatch(body, face)) {
            return {};
        }
        const auto& range = body.Shell().geometry_->surfaces_[face].Domain().range_;
        return std::array{*range[0], *range[1]};
    }
    if (index_->round_) {
        const auto&  a     = *index_->round_->outer_;
        const auto&  plane = *index_->Plane(face);
        const auto   delta = a.origin_ + (face ? a.height_ : 0.) * a.z_ - plane.origin_;
        const double x = glm::dot(delta, plane.du_), y = glm::dot(delta, plane.dv_),
                     r = face ? a.end_radius_ : a.radius_;
        return std::array{glm::dvec2(x - r, x + r), glm::dvec2(y - r, y + r)};
    }
    if (!index_->Exact(face)) {
        return {};
    }
    const auto edges = body.FaceEdges(face);
    if (edges.empty()) {
        return {};
    }
    auto lo = edges.front().uv_, hi = lo;
    for (const auto& e : edges) {
        lo = glm::min(lo, e.uv_);
        hi = glm::max(hi, e.uv_);
    }
    return std::array{glm::dvec2(lo.x, hi.x), glm::dvec2(lo.y, hi.y)};
}

/**
 * @brief Slices all trim loops by a constant U line.
 * @param face Face index in the snapshot.
 * @param u Finite coordinate in the native U space.
 * @return Sorted interior V intervals or no value on failure.
 */
std::optional<std::vector<glm::dvec2>> BodyQuery::VSpans(std::size_t face, double u) const {
    const auto box = UVBounds(face);
    if (!box || !std::isfinite(u)) {
        return {};
    }
    const auto [x, y] = *box;
    std::vector<glm::dvec2> spans;
    if (u < x.x || u > x.y) {
        return spans;
    }
    if (!index_->Plane(face)) {
        spans.push_back(y);
        return spans;
    }
    if (index_->round_) {
        const auto   dx     = std::abs(u - std::midpoint(x.x, x.y));
        const auto   middle = std::midpoint(y.x, y.y);
        const auto   half = [dx](double r) { return std::sqrt(std::max(0., (r - dx) * (r + dx))); };
        const auto&  profile = *index_->round_;
        const double outer   = half(face ? profile.outer_->end_radius_ : profile.outer_->radius_);
        const double inner   = profile.inner_ ? half(profile.inner_->radius_) : 0.;
        if (inner > 0.) {
            spans.emplace_back(middle - outer, middle - inner);
            spans.emplace_back(middle + inner, middle + outer);
        } else if (outer > 0.) {
            spans.emplace_back(middle - outer, middle + outer);
        }
        return spans;
    }
    /*
     * Intersect both one-sided interiors. This removes collinear boundary
     * stretches at hole walls without perturbing a narrow neighbouring span.
     */
    const auto left  = Crossings(index_->body_, face, u, false),
               right = Crossings(index_->body_, face, u, true);
    if (left.size() % 2 || right.size() % 2) {
        return {};
    }
    for (std::size_t i = 0, j = 0; i < left.size() && j < right.size();) {
        const auto lo = std::max(left[i], right[j]), hi = std::min(left[i + 1], right[j + 1]);
        if (lo < hi) {
            spans.emplace_back(lo, hi);
        }
        if (left[i + 1] < right[j + 1]) {
            i += 2;
        } else {
            j += 2;
        }
    }
    return spans;
}

/**
 * @brief Samples the support within the face parameter box without testing its loops.
 * @param face Face index in the snapshot.
 * @param uv Native surface parameters.
 * @return Position, outward normal and area scale or no value on failure.
 */
std::optional<FaceSample> BodyQuery::Sample(std::size_t face, glm::dvec2 uv) const noexcept {
    const auto bounds = UVBounds(face);
    if (!bounds) {
        return {};
    }
    for (int i = 0; i < 2; ++i) {
        if (!(uv[i] >= (*bounds)[i].x && uv[i] <= (*bounds)[i].y)) {
            return {};
        }
    }
    if (const auto* plane = index_->Plane(face)) {
        const auto p = index_->body_.Shell().FacePoint(face, uv);
        if (!p) {
            return {};
        }
        return FaceSample{
            *p, index_->normals_[face], glm::length(glm::cross(plane->du_, plane->dv_))};
    }
    const auto& g   = *index_->body_.Shell().geometry_;
    const auto  jet = g.surfaces_[face].Jet(uv.x, uv.y, 1);
    if (!jet) {
        return {};
    }
    const auto   area  = glm::cross(jet->du_, jet->dv_);
    const double scale = glm::length(area);
    if (!(scale > 0. && std::isfinite(scale))) {
        return {};
    }
    return FaceSample{jet->point_, (g.reversed_[face] ? -area : area) / scale, scale};
}

/**
 * @brief Samples every directed trim at equally spaced fractions including endpoints.
 * @param count Samples per trim from two to 257.
 * @return Native UV samples in boundary order or no value on failure.
 */
std::optional<std::vector<glm::dvec2>> BodyQuery::BoundarySamples(std::size_t face, unsigned count)
    const {
    if (!index_ || count < 2 || count > 257 || face >= index_->normals_.size()) {
        return {};
    }
    const auto&             body  = index_->body_;
    const auto&             shell = body.Shell();
    std::vector<glm::dvec2> result;
    const auto              edges = body.FaceEdges(face);
    result.reserve(edges.size() * count);
    for (const auto& e : edges) {
        const auto use = std::size_t(&e - shell.uses_.data());
        for (unsigned i = 0; i < count; ++i) {
            const auto uv = shell.TrimPoint(use, double(i) / (count - 1));
            if (!uv) {
                return {};
            }
            result.push_back(*uv);
        }
    }
    return result;
}

}
