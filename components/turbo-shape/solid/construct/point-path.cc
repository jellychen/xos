/**
 * @file point-path.cc
 * @brief Interpolates spatial sketch splines with centripetal Catmull-Rom tangents.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "point-path.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

namespace {

using Point = glm::dvec3;

/**
 * @brief Checks finite coordinates and length before any tangent division.
 * @param p Cartesian endpoint or control point.
 * @return True within the modelling coordinate range.
 */
bool Bounded(Point p) {
    const auto a = glm::abs(p);
    return a.x <= 1.e9 && a.y <= 1.e9 && a.z <= 1.e9;
}

/**
 * @brief Appends a line chain or the exact cubic spans of a drawing spline.
 * @param piece Fit points with traversal flags.
 * @param out Private result discarded on failure.
 * @return False for duplicate neighbours or an unresolved curve.
 */
bool Interpolate(const PointPiece& piece, std::vector<Curve>& out) {
    const auto points = piece.points_;
    const auto count  = points.size();
    if (count < 2 || !std::ranges::all_of(points, Bounded)) {
        return false;
    }
    const auto at = [&](std::size_t i) { return points[piece.reversed_ ? count - 1 - i : i]; };
    if (!piece.spline_) {
        for (std::size_t i = 1; i < count; ++i) {
            auto edge = Curve::LineChecked(at(i - 1), at(i));
            if (!edge) {
                return false;
            }
            out.push_back(std::move(*edge));
        }
        return true;
    }

    /*
     * Mirrored end points give the one-sided secant. Interior tangents
     * use the opposite knot interval as the weight of each secant.
     * Differences keep small spans accurate far from the world origin.
     */
    const auto basis     = Basis::Uniform(3);
    auto       increment = at(1) - at(0);
    auto       h         = std::sqrt(glm::length(increment));
    if (!(h > 0.)) {
        return false;
    }
    auto tangent = increment / h;
    for (std::size_t i = 1; i < count; ++i) {
        auto end  = increment / h;
        auto next = h;
        if (i + 1 < count) {
            const auto delta = at(i + 1) - at(i);
            next             = std::sqrt(glm::length(delta));
            if (!(next > 0.)) {
                return false;
            }
            end       = (next * end + (h / next) * delta) / (h + next);
            increment = delta;
        }
        const auto       a = at(i - 1), b = at(i);
        const std::array row{
            glm::dvec4(a, 1.),
            glm::dvec4(a + (h / 3.) * tangent, 1.),
            glm::dvec4(b - (h / 3.) * end, 1.),
            glm::dvec4(b, 1.)};
        auto edge = Curve::Create(*basis, row);
        if (!edge) {
            return false;
        }
        out.push_back(std::move(*edge));
        h       = next;
        tangent = end;
    }
    return true;
}
}

/**
 * @brief Converts borrowed sketch curves and checks the entire ordered chain.
 * @param path Ordered pieces with independent traversal flags.
 * @return A connected chain, or an empty array on failure.
 */
std::vector<Curve> PathCurves(std::span<const PointPiece> path) {
    if (path.empty() || path.size() > 1000) {
        return {};
    }
    std::size_t count = 0, controls = 0;
    for (const auto& piece : path) {
        if (piece.spans_.empty() == piece.points_.empty() ||
            (!piece.spans_.empty() && piece.spline_)) {
            return {};
        }
        const auto length = piece.points_.empty() ? piece.spans_.size() : piece.points_.size() - 1;
        if (!length || length > 1000 - count) {
            return {};
        }
        count += length;
        for (const auto& curve : piece.spans_) {
            const auto row = curve.Controls();
            controls += row.size();
            if (controls > 65536 || row.size() < 2 || !curve.Space().IsClamped()) {
                return {};
            }

            // A linear path interpolates every adjacent pair. A closed higher-degree
            // span can share its endpoints, but its whole polygon cannot be a point.
            const bool linear = curve.Space().Degree() == 1;
            bool       moved  = false;
            Point      previous{};
            for (std::size_t i = 0; i < row.size(); ++i) {
                if (!(row[i].w > 0.)) {
                    return {};
                }
                const Point current = Point(row[i]) / row[i].w;
                if (!Bounded(current) || (linear && i && current == previous)) {
                    return {};
                }
                moved |= i && current != previous;
                previous = current;
            }
            if (!moved) {
                return {};
            }
        }
    }
    std::vector<Curve> out;
    out.reserve(count);
    for (const auto& piece : path) {
        if (!piece.points_.empty()) {
            if (!Interpolate(piece, out)) {
                return {};
            }
        } else if (piece.reversed_) {
            for (std::size_t i = piece.spans_.size(); i > 0; --i) {
                auto span = piece.spans_[i - 1].ReversedChecked();
                if (!span) {
                    return {};
                }
                out.push_back(std::move(*span));
            }
        } else {
            out.insert(out.end(), piece.spans_.begin(), piece.spans_.end());
        }
    }
    for (std::size_t i = 1; i < out.size(); ++i) {
        const auto a = out[i - 1].Controls().back(), b = out[i].Controls().front();
        const auto p = Point(a) / a.w, q = Point(b) / b.w;
        if (!(glm::distance(p, q) <= 1.e-11 + 1.e-14 * glm::length(p))) {
            return {};
        }
    }
    return out;
}
}
