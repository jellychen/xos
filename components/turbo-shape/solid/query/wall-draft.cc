/**
 * @file wall-draft.cc
 * @brief Measures wall draft at shared edges and verifies extruded control nets.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "wall-draft.h"
#include "body-query.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

namespace {
using Point = glm::dvec3;

/**
 * @brief Checks one tensor direction for equal-weight translations parallel to a given normal.
 * @param net Original control mesh.
 * @param axis Index along which the rows move.
 * @param n Unit reference direction.
 * @return True when every row is a translation of the first.
 */
bool RowsMove(const Tensor& net, unsigned axis, Point n) {
    const auto count = net.basis_[axis].Count(), width = net.basis_[1 - axis].Count();
    const auto at = [&](std::size_t i, std::size_t j) -> const glm::dvec4& {
        return net.controls_[axis ? i * width + j : i + j * count];
    };
    if (count < 2 || width < 2) {
        return false;
    }
    double size = 1.;
    for (std::size_t j = 0; j < width; ++j) {
        const auto& h = at(0, j);
        if (!(h.w > 0.)) {
            return false;
        }
        const auto p = glm::abs(Point(h) / h.w);
        size         = std::max({size, p.x, p.y, p.z});
    }
    const auto tol = 1.e-9 * size;
    for (std::size_t i = 1; i < count; ++i) {
        Point shift(0.);
        for (std::size_t j = 0; j < width; ++j) {
            const auto& a = at(i, j);
            const auto& b = at(0, j);
            if (!(a.w > 0.) || std::abs(a.w - b.w) > 1.e-12 * std::max(1., std::abs(b.w))) {
                return false;
            }
            const auto delta = Point(a) / a.w - Point(b) / b.w;
            if (!j) {
                shift = delta;
                if (!(glm::length(glm::cross(shift, n)) <= tol)) {
                    return false;
                }
            } else if (!(glm::length(delta - shift) <= tol)) {
                return false;
            }
        }
    }
    return true;
}

/**
 * @brief Normalizes a nonzero vector without applying a model tolerance.
 * @param v Normal to update.
 * @return True for finite positive length.
 */
bool Normalize(Point& v) {
    const auto length = glm::length(v);
    if (!(length > 0. && std::isfinite(length))) {
        return false;
    }
    v /= length;
    return true;
}
}

/**
 * @brief Measures common wall draft relative to a planar face.
 * @param body Original solid.
 * @param face Index of the reference face.
 * @return Draft result or no value for a missing or nonplanar reference.
 */
std::optional<WallDraft> WallsDraftTo(const Body& body, std::size_t face) {
    if (!body || face >= body.Shell().faces_.size()) {
        return {};
    }
    const auto& shell = body.Shell();
    const auto& g     = shell.geometry_;
    const auto* plane =
        g ? std::get_if<PlaneForm>(g->surfaces_[face].Form()) : &shell.faces_[face].plane_;
    if (!plane) {
        return {};
    }
    auto axis = glm::cross(plane->du_, plane->dv_);
    if (!Normalize(axis)) {
        return {};
    }
    const BodyQuery       query(body);
    std::optional<double> common;
    for (const auto& use : body.FaceEdges(face)) {
        const auto other = use.twin_;
        const auto wall  = shell.loops_[shell.uses_[other].loop_].face_;
        if (wall == face) {
            continue;
        }
        const auto u = shell.TrimPoint(std::size_t(&use - shell.uses_.data()), .5);
        const auto v = shell.TrimPoint(other, .5);
        if (!u || !v) {
            return WallDraft{};
        }
        auto n = query.FaceNormal(face, *u), nu = query.FaceNormal(wall, *v);
        if (!n || !nu || !Normalize(*n) || !Normalize(*nu) ||
            glm::length(glm::cross(*n, axis)) > 1.e-9) {
            return WallDraft{};
        }
        const auto rise  = glm::dot(*nu, *n);
        double     angle = std::atan2(-rise, glm::length(*nu - *n * rise));
        if (g) {
            const auto& support = g->surfaces_[wall];
            if (const auto* line = support.LinearSupport()) {
                auto z = line->z_;
                if (!Normalize(z) || glm::length(glm::cross(z, *n)) > 1.e-9) {
                    return WallDraft{};
                }
                if (line->radius_ == line->end_radius_) {
                    angle = 0.;
                }
            } else if (const auto* net = support.ControlNet()) {
                if (!RowsMove(*net, 0, *n) && !RowsMove(*net, 1, *n)) {
                    return WallDraft{};
                }
                angle = 0.;
            } else if (!std::get_if<PlaneForm>(support.Form())) {
                return WallDraft{};
            }
        }
        if (!(std::abs(angle) <= 85. * std::numbers::pi / 180.) ||
            (common && std::abs(angle - *common) > 1.e-9)) {
            return WallDraft{};
        }
        if (!common) {
            common = angle;
        }
    }
    return WallDraft{true, common.value_or(0.)};
}

}
