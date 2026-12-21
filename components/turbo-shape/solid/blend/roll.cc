/**
 * @file roll.cc
 * @brief Projects rational circular sections and constructs spherical corner patches.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "roll.h"

#include <cmath>
#include <numbers>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Detail {

/**
 * @brief Trims an exact circular cylinder along its generators against two end planes.
 * @param first Start and end points on the first contact rail.
 * @param planes Cutting plane normals at those contacts.
 * @param a Radial unit direction at the first rail.
 * @param b Radial unit direction at the second rail.
 * @param radius Rolling radius.
 * @return A regular tensor sheet with U following the round or an invalid surface.
 */
Surface Roll(
    const std::array<glm::dvec3, 2>& first,
    const std::array<glm::dvec3, 2>& planes,
    glm::dvec3                       a,
    glm::dvec3                       b,
    double                           radius) {
    const auto axis   = glm::normalize(glm::cross(a, b));
    const auto cosine = glm::dot(a, b);

    /*
     * An orthogonal turn must keep a single quadratic span on both sides
     * of a mitre after rotating the input frame.
     */
    const auto   angle  = std::abs(cosine) < 1.e-14
                              ? .5 * std::numbers::pi
                              : std::atan2(glm::length(glm::cross(a, b)), cosine);
    const auto   center = first[0] - radius * a;
    auto         run    = first[1] - first[0];
    const double height = glm::length(run);
    if (!(height > 0. && angle > 0. && angle < std::numbers::pi)) {
        return {};
    }
    run /= height;

    /*
     * Keep an exact cylindrical support for square ends. The native quarter
     * circle parameter is rational, so fractional turns require inversion.
     */
    const double sense = glm::dot(axis, run);
    if (std::abs(sense) > 1. - 1e-13 && glm::length(glm::cross(planes[0], axis)) < 1e-14 &&
        glm::length(glm::cross(planes[1], axis)) < 1e-14 && sense > 0.) {
        const double q    = std::floor(angle / (.5 * std::numbers::pi));
        const double half = .5 * angle - .25 * q * std::numbers::pi;
        const double s    = std::sin(half);
        const double u    = q + s / (s + std::sin(.25 * std::numbers::pi - half));
        return Surface::CylinderPatch(
            {center, a, glm::cross(axis, a)}, radius, {0., u}, {0., height});
    }
    const auto arc = Curve::Arc({}, radius * a, axis, angle);
    if (!arc) {
        return {};
    }
    Tensor net{
        {arc->Space(), *Basis::Uniform(1)},
        {}
    };
    const auto row = arc->Controls().size();
    net.controls_.reserve(2 * row);
    for (unsigned i = 0; i < 2; ++i) {
        const auto n     = planes[i];
        const auto denom = glm::dot(axis, n);
        if (!(std::abs(denom) > 1e-12)) {
            return {};
        }
        for (auto p : arc->Controls()) {
            const auto local = glm::dvec3(p) - radius * p.w * a;
            const auto cut   = local - axis * (glm::dot(local, n) / denom);
            net.controls_.emplace_back(first[i] * p.w + cut, p.w);
        }
    }

    /*
     * The same positive weights occur on both rows. Strictly ordered
     * generators at every control bound the gap over the entire patch.
     */
    for (std::size_t i = 0; i < row; ++i) {
        if (!(glm::dot(glm::dvec3(net.controls_[i + row] - net.controls_[i]), run) > 0.)) {
            return {};
        }
    }
    return Surface::Nurbs(std::move(net));
}

/**
 * @brief Closes three orthogonal equal rounds with a rational spherical octant.
 * @param center Rolling center.
 * @param rays Three ordered axis vectors scaled by the radius.
 * @return A sphere patch whose last row collapses to a single pole.
 */
Surface Octant(glm::dvec3 center, const std::array<glm::dvec3, 3>& rays) {
    constexpr auto kWeight = std::numbers::sqrt2 * .5;
    const auto     space   = *Basis::Uniform(2);
    Tensor         net{
                {space, space},
                {}
    };
    net.controls_.reserve(9);
    for (unsigned j = 0; j < 3; ++j) {
        for (unsigned i = 0; i < 3; ++i) {
            const auto radial = i == 1 ? rays[0] + rays[1] : rays[i / 2];
            const auto p =
                center + (j < 2 ? radial : glm::dvec3{}) + (j > 0 ? rays[2] : glm::dvec3{});
            const auto w = (i == 1 ? kWeight : 1.) * (j == 1 ? kWeight : 1.);
            net.controls_.emplace_back(p * w, w);
        }
    }
    return Surface::Nurbs(std::move(net));
}

}
