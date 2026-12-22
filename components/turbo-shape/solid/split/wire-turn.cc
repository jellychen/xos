/**
 * @file wire-turn.cc
 * @brief Tests winding, touching and crossing of a projected three-dimensional wire.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "wire.h"

#include "solid/affine/orthogonal.h"

#include <algorithm>
#include <cmath>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Detail {
namespace {

using UV = glm::dvec2;

/**
 * @brief Computes the signed doubled area relative to a directed edge.
 * @param a Start point.
 * @param b End point.
 * @param p Query point.
 * @return Signed cross product.
 */
double Side(UV a, UV b, UV p) noexcept {
    return (b.x - a.x) * (p.y - a.y) - (b.y - a.y) * (p.x - a.x);
}

/**
 * @brief Tests a closed segment including its endpoint tolerance.
 * @param a Start point.
 * @param b End point.
 * @param length Edge length.
 * @param p Test point.
 * @param tolerance Distance tolerance.
 * @return True for a projected contact.
 */
bool OnSegment(UV a, UV b, double length, UV p, double tolerance) noexcept {
    const double dot = glm::dot(p - a, b - a), band = tolerance * length;
    return std::abs(Side(a, b, p)) <= band && dot >= -band && dot <= length * length + band;
}

}

/**
 * @brief Uses the original loop for area and removes only consecutive near duplicates for contact.
 * @param points Ordered spatial samples including the repeated endpoint.
 * @param direction Sweep axis.
 * @return Winding if distinct from zero and free of nonadjacent contacts.
 */
std::optional<bool> WireTurn(std::span<const glm::dvec3> points, glm::dvec3 direction) {
    if (points.size() < 4 || points.size() > 8192 || !Unitize(direction)) {
        return {};
    }

    /*
     * Anchor both the projected points and the area sum at the first sample.
     * The auxiliary axis must not approach the direction of projection.
     */
    const glm::dvec3 pick =
        std::abs(direction.x) < .9 ? glm::dvec3(1., 0., 0.) : glm::dvec3(0., 1., 0.);
    auto u = pick - direction * glm::dot(pick, direction);
    u /= std::max({std::abs(u.x), std::abs(u.y), std::abs(u.z)});
    if (!Unitize(u)) {
        return {};
    }
    const auto      v = glm::cross(direction, u);
    std::vector<UV> flat;
    flat.reserve(points.size());
    double     size = 0., area = 0.;
    glm::dvec3 previous(0.);
    for (auto point : points) {
        const auto offset = point - points.front();
        const UV   p(glm::dot(offset, u), glm::dot(offset, v));
        if (!std::isfinite(p.x) || !std::isfinite(p.y)) {
            return {};
        }
        flat.push_back(p);
        size = std::max({size, std::abs(p.x), std::abs(p.y)});
        area += glm::dot(glm::cross(previous, offset), direction);
        previous = offset;
    }
    area *= .5;
    const double tolerance = 1.e-9 * size, epsilon = tolerance * size;
    if (!(std::isfinite(area) && std::abs(area) > epsilon)) {
        return {};
    }

    /*
     * Reuse the projection buffer. Every candidate is compared against the last
     * retained point, so a chain of tiny steps can still advance along an edge.
     */
    std::size_t kept = 1;
    for (std::size_t i = 1; i < flat.size(); ++i) {
        const auto delta = flat[i] - flat[kept - 1];
        if (glm::dot(delta, delta) > tolerance * tolerance) {
            flat[kept++] = flat[i];
        }
    }
    std::vector<double> lengths(kept - 1);
    for (std::size_t i = 0; i + 1 < kept; ++i) {
        lengths[i] = glm::distance(flat[i], flat[i + 1]);
    }

    /*
     * Adjacent chords necessarily touch. Exclude the wraparound pair as well.
     * A proper crossing or an endpoint on another chord makes the turn ambiguous.
     */
    const auto opposite = [epsilon](double a, double b) {
        return (a > epsilon && b < -epsilon) || (a < -epsilon && b > epsilon);
    };
    for (std::size_t i = 0; i + 1 < kept; ++i) {
        const auto a = flat[i], b = flat[i + 1];
        for (std::size_t j = i + 2; j + 1 < kept; ++j) {
            if (i == 0 && j + 2 == kept) {
                continue;
            }
            const auto c = flat[j], d = flat[j + 1];
            if ((opposite(Side(a, b, c), Side(a, b, d)) &&
                 opposite(Side(c, d, a), Side(c, d, b))) ||
                OnSegment(a, b, lengths[i], c, tolerance) ||
                OnSegment(a, b, lengths[i], d, tolerance) ||
                OnSegment(c, d, lengths[j], a, tolerance) ||
                OnSegment(c, d, lengths[j], b, tolerance)) {
                return {};
            }
        }
    }
    return area > 0.;
}

}
