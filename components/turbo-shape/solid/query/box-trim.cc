/**
 * @file box-trim.cc
 * @brief Projects box edges and preserves the UV reflection used by outward orientation.
 * @details Adapted from USD BRep SmPlane, SmAxis2Placement and SmFace. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "box-trim.h"

#include "contact-face.h"
#include "trim-mirror.h"
#include "solid/curve/plane-section.h"

#include <cmath>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Detail {

/**
 * @brief Checks for an unrotated four-corner extrusion with preserved sketch dimensions.
 * @param body Immutable extrusion or another supported body type.
 * @return The original dimensions before translation, absent for general profiles.
 */
std::optional<glm::dvec3> BoxTrim::Dimensions(const Body& body) noexcept {
    const auto& shell = body.Shell();
    if (!body.IsExtrusion() || shell.geometry_ || shell.faces_.size() != 6 ||
        shell.vertices_.size() != 8 || !(body.Height() > 0.)) {
        return {};
    }
    const auto& lid  = shell.faces_[1].plane_;
    const auto  uses = body.FaceEdges(1);
    if (uses.size() != 4 || lid.du_ != glm::dvec3(1., 0., 0.) ||
        lid.dv_ != glm::dvec3(0., 1., 0.)) {
        return {};
    }
    const auto size = uses[2].uv_;
    if (!(size.x > 0. && size.y > 0.) || uses[0].uv_ != glm::dvec2(0.) ||
        uses[1].uv_ != glm::dvec2(size.x, 0.) || uses[3].uv_ != glm::dvec2(0., size.y)) {
        return {};
    }
    return glm::dvec3(size, body.Height());
}

namespace {
/**
 * @brief Clips only the moving coordinate of a projected line to its natural interval.
 * @param length Projected distance between the two translated vertices.
 * @param limit Maximum coordinate of the original plane.
 * @return Upper projected endpoint after the unit-interval tolerance test.
 */
double Clip(double length, double limit) noexcept {
    const double t = limit / length;
    return t < 1. && 1. - t > 1.e-12 ? t * length : length;
}

}

/**
 * @brief Reconstructs a plane without allocating an index or building UV trims.
 * @param size Original extrusion dimensions.
 * @param box Exact world bounds of this face.
 * @param outward Exterior normal.
 * @param chart Reconstructed support and expanded bounds.
 * @param domain Upper limit of the zero-based UV rectangle.
 * @return Whether the UV axes were exchanged, absent for an invalid rectangle.
 */
std::optional<bool> BoxTrim::Chart(
    glm::dvec3     size,
    const FaceBox& box,
    glm::dvec3     outward,
    PlanarChart&   chart,
    glm::dvec2&    domain) noexcept {
    /*
     * CreateBox builds XY, YZ and XZ planes. Only the planes facing the interior
     * exchange their axes during stitching. Their scales are rebuilt from the net.
     */
    const auto delta  = box.high_ - box.low_;
    const int  normal = delta.x == 0. ? 0 : delta.y == 0. ? 1 : 2;
    int        u = normal == 0 ? 1 : 0, v = normal == 2 ? 1 : 2;
    const bool swap = normal == 1 ? outward[normal] > 0. : outward[normal] < 0.;
    if (swap) {
        std::swap(u, v);
    }
    if (!(delta[u] > 0. && delta[v] > 0.) || delta[normal] != 0.) {
        return {};
    }
    domain              = {size[u], size[v]};
    chart.scale_        = glm::dvec2(1.);
    chart.frame_        = {box.low_, glm::dvec3(0.), glm::dvec3(0.)};
    chart.frame_.du_[u] = 1.;
    chart.frame_.dv_[v] = 1.;
    chart.low_          = box.low_ - ZoneTolerance();
    chart.high_         = box.high_ + ZoneTolerance();
    if (swap) {
        chart.scale_ = glm::dvec2(delta[u], delta[v]) / domain;
    }

    return swap;
}

/**
 * @brief Replays the plane construction and the subsequent orientation change for a box.
 * @param face Bounded face with outward normal and vertex bounds.
 * @return A fixed-size trim, absent when the body requires general projection.
 */
std::optional<BoxTrim> BoxTrim::Read(const ContactFace& face) noexcept {
    const auto size = Dimensions(face.index_.body_);
    if (!size) {
        return {};
    }

    BoxTrim    trim;
    const auto mirrored = Chart(*size, face.box_, face.normal_, trim.chart_, trim.domain_);
    if (!mirrored) {
        return {};
    }
    const bool swap         = *mirrored;
    trim.mirrored_          = swap;
    const auto       domain = trim.domain_;
    const auto       delta  = face.box_.high_ - face.box_.low_;
    const glm::dvec2 extent(
        glm::dot(delta, trim.chart_.frame_.du_), glm::dot(delta, trim.chart_.frame_.dv_));

    /*
     * Consecutive edges can have different endpoint roundoff. Retain each line's
     * own projection instead of sharing one rounded UV value at the corner.
     */
    for (unsigned i = 0; i < 4; ++i) {
        const unsigned side  = (i + (swap ? 0 : 3)) % 4;
        const unsigned axis  = side % 2;
        const unsigned fixed = 1 - axis;
        auto&          edge  = trim.poles_[i];
        trim.ends_[i]        = domain[axis];
        edge[0]              = glm::dvec2(0.);
        edge[0][fixed]       = side == 1 || side == 2 ? extent[fixed] : 0.;
        edge[1]              = edge[0];
        edge[1][axis]        = Clip(extent[axis], domain[axis]);
        if (side >= 2) {
            std::swap(edge[0], edge[1]);
        }
        if (swap) {
            edge[0] = MirrorTrim({edge[0].y, edge[0].x});
            edge[1] = MirrorTrim({edge[1].y, edge[1].x});
        }
    }
    return trim;
}

}
