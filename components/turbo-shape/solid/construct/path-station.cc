/**
 * @file path-station.cc
 * @brief Evaluates rotation-minimizing, directed and rail-driven section maps.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "path-station.h"

#include <cmath>
#include <numbers>
#include <glm/geometric.hpp>
#include <glm/matrix.hpp>

namespace XOS::TS::Solid::Detail {

namespace {

using Point  = glm::dvec3;
using Matrix = glm::dmat3;

/**
 * @brief Returns a rotation about a unit axis.
 * @param axis Oriented unit direction.
 * @param angle Signed angle in radians.
 * @return Column-vector rotation matrix.
 */
Matrix Rotation(Point axis, double angle) {
    const auto c = std::cos(angle), s = std::sin(angle);
    Matrix     m(1.);
    for (unsigned i = 0; i < 3; ++i) {
        auto& v = m[i];
        v       = c * v + s * glm::cross(axis, v) + (1. - c) * glm::dot(axis, v) * axis;
    }
    return m;
}

/**
 * @brief Finds a unique transverse intersection with the station plane.
 * @param rail Guide vertices in path order.
 * @param s Station plane.
 * @param epsilon Length resolution.
 * @return A single crossing including endpoints, empty for tangency or ambiguity.
 */
std::optional<Point> Crossing(std::span<const Point> rail, const PathStation& s, double epsilon) {
    std::optional<Point> hit;
    double               previous = 0.;
    for (std::size_t i = 0; i < rail.size(); ++i) {
        const auto height = glm::dot(rail[i] - s.point_, s.tangent_);
        if (!std::isfinite(height) || (i && !(glm::distance(rail[i - 1], rail[i]) > epsilon))) {
            return {};
        }
        if (std::abs(height) <= epsilon) {
            if (hit || (i && std::abs(previous) <= epsilon)) {
                return {};
            }
            if (i && i + 1 < rail.size() &&
                previous * glm::dot(rail[i + 1] - s.point_, s.tangent_) >= 0.) {
                return {};
            }
            hit = rail[i];
        } else if (i && std::abs(previous) > epsilon && previous * height < 0.) {
            if (hit) {
                return {};
            }
            hit = rail[i - 1] + (previous / (previous - height)) * (rail[i] - rail[i - 1]);
        }
        previous = height;
    }
    return hit;
}

/**
 * @brief Places a section using its guide-plane intersections.
 * @param s Current station.
 * @param options One or two polylines and their fitting rule.
 * @param epsilon Minimum guide separation.
 * @param anchor Receives the point fixed to the path or first guide.
 * @param basis Receives the along and transverse directions with scale.
 * @return True when the guide frame is unique and regular.
 */
bool RailFrame(
    const PathStation&  s,
    const SweepOptions& options,
    double              epsilon,
    Point&              anchor,
    Matrix&             basis) {
    const auto& rails = options.rails_;
    const auto  a =
        rails.size() == 1 ? std::optional<Point>(s.point_) : Crossing(rails.front(), s, epsilon);
    const auto b = Crossing(rails.back(), s, epsilon);
    if (!a || !b || s.excess_ != 0.) {
        return false;
    }
    const auto d      = *b - *a;
    const auto across = d - glm::dot(d, s.tangent_) * s.tangent_;
    const auto size   = glm::length(across);
    if (!(size > epsilon && std::isfinite(size))) {
        return false;
    }
    anchor = *a;
    basis  = Matrix(
        s.tangent_,
        across,
        glm::cross(s.tangent_, options.rail_fit_ == RailFit::SCALE ? across : across / size));
    return true;
}

/**
 * @brief Constructs the orthonormal frame for a fixed world direction.
 * @param t Unit tangent.
 * @param up Normalized fixed direction.
 * @param basis Receives the frame columns.
 * @return False for a direction nearly parallel to the tangent.
 */
bool Directed(Point t, Point up, Matrix& basis) {
    const auto d    = up - glm::dot(t, up) * t;
    const auto size = glm::length(d);
    if (!(size > 1.e-3)) {
        return false;
    }
    basis = Matrix(t, d / size, glm::cross(t, d / size));
    return true;
}
}

/**
 * @brief Computes absolute section placements, with no published partial result.
 * @param path Unit tangents and accumulated arc lengths.
 * @param normal Oriented profile normal.
 * @param options Section transport, deformation and rail constraints.
 * @return Section maps or an empty vector for an invalid motion.
 */
std::vector<glm::dmat4>
PlaceSections(std::span<const PathStation> path, Point normal, const SweepOptions& options) {
    if (path.size() < 2 || path.size() > 4096 || !(path.back().length_ > 0.)) {
        return {};
    }
    std::vector<glm::dmat4> maps;
    maps.reserve(path.size());
    const auto length   = path.back().length_;
    const auto epsilon  = 1.e-9 * (1. + length);
    auto       previous = path.front().tangent_;
    auto       pivot    = path.front().point_;
    Matrix     turn(1.), initial(1.);
    const auto up =
        options.frame_ == SweepFrame::DIRECTION ? glm::normalize(options.direction_) : Point{};
    for (const auto& s : path) {
        auto   anchor = s.point_;
        Matrix map(1.);
        if (!options.rails_.empty()) {
            if (!RailFrame(s, options, epsilon, anchor, map)) {
                return {};
            }
            if (maps.empty()) {
                pivot   = anchor;
                initial = glm::inverse(map);
            }
            map = map * initial;
        } else {
            const auto t = s.tangent_;
            if (options.frame_ == SweepFrame::TRANSLATE) {
                if (!(glm::dot(t, normal) > std::sin(std::numbers::pi / 36.))) {
                    return {};
                }
            } else if (options.frame_ == SweepFrame::DIRECTION) {
                Matrix basis;
                if (!Directed(t, up, basis)) {
                    return {};
                }
                if (maps.empty()) {
                    initial = glm::transpose(basis);
                }
                turn = basis * initial;
            } else {
                const auto axis = glm::cross(previous, t);
                const auto sine = glm::length(axis), cosine = glm::dot(previous, t);
                if (sine > 1.e-15) {
                    turn = Rotation(axis / sine, std::atan2(sine, cosine)) * turn;
                } else if (!(cosine > 0.)) {
                    return {};
                }
            }
            previous         = t;
            const auto u     = s.length_ / length;
            const auto scale = 1. + u * (options.scale_ - 1.);
            map              = turn * Rotation(normal, u * options.twist_) *
                  (scale * Matrix(1.) + (1. - scale) * glm::outerProduct(normal, normal));
            if (s.excess_ && options.frame_ != SweepFrame::TRANSLATE) {
                map = (Matrix(1.) + s.excess_ * glm::outerProduct(s.across_, s.across_)) * map;
            }
        }
        /*
         * Complete the second half turn before approaching the next
         * bisector. Connecting two bisectors directly adds a spurious
         * roll when successive bend planes differ.
         */
        if (options.frame_ == SweepFrame::FOLLOW && s.outgoing_ != Point{}) {
            const auto axis = glm::cross(previous, s.outgoing_);
            const auto sine = glm::length(axis);
            if (!(sine > 0.)) {
                return {};
            }
            turn = Rotation(axis / sine, std::atan2(sine, glm::dot(previous, s.outgoing_))) * turn;
            previous = s.outgoing_;
        }
        auto& affine = maps.emplace_back(map);
        affine[3]    = glm::dvec4(anchor - map * pivot, 1.);
        if (!(glm::determinant(map) > 0. && std::isfinite(glm::length(affine[3])))) {
            return {};
        }
    }
    maps.front() = glm::dmat4(1.);
    return maps;
}
}
