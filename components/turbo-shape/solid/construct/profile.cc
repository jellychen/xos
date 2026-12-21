/**
 * @file profile.cc
 * @brief Recovers the section plane and splits positive curves into monotone spans.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "profile.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Detail {
namespace {
using Point = glm::dvec3;

/**
 * @brief Recovers the Euclidean point of a positive rational control.
 * @param p Homogeneous coordinate.
 * @return Unweighted spatial point.
 */
Point Cartesian(glm::dvec4 p) noexcept {
    return Point(p) / p.w;
}

/**
 * @brief Divides a curved rail until each span advances strictly along its chord.
 * @details Positive weights preserve the order of a strictly increasing projection.
 * A bounded split budget rejects stationary or retraced spans.
 * @param curve Single Bezier segment.
 * @param epsilon Minimum chord advance.
 * @param depth Remaining bisections per branch.
 * @param pieces Receives nondegenerate spans in traversal order.
 * @return True when the entire segment is represented.
 */
bool Append(const Curve& curve, double epsilon, unsigned depth, std::vector<Curve>& pieces) {
    if (pieces.size() >= 4096) {
        return false;
    }
    const auto row      = curve.Controls();
    const auto chord    = Cartesian(row.back()) - Cartesian(row.front());
    const auto length   = glm::length(chord);
    bool       advances = length > epsilon;
    for (std::size_t i = 1; i < row.size() && advances; ++i) {
        advances = glm::dot(chord, Cartesian(row[i]) - Cartesian(row[i - 1])) > epsilon * length;
    }
    if (advances) {
        pieces.push_back(curve);
        return true;
    }
    if (!depth || row.size() == 2) {
        return false;
    }
    const auto range  = curve.Space().Range();
    auto       halves = curve.Split(std::midpoint(range.x, range.y));
    return halves && Append(halves->first, epsilon, depth - 1, pieces) &&
           Append(halves->second, epsilon, depth - 1, pieces);
}

}

/**
 * @brief Chooses a well-conditioned plane from the longest baseline and greatest altitude.
 * @param profile Clamped spatial curves.
 * @param direction Unit travel direction.
 * @param frame Receives an orthonormal plane facing along the sweep.
 * @param epsilon Receives the coordinate roundoff allowance.
 * @return True only if every control lies in the common plane.
 */
bool Placement(std::span<const Curve> profile, Point direction, PlaneForm& frame, double& epsilon) {
    if (profile.empty() || profile.size() > 4096 || profile.front().Controls().empty()) {
        return false;
    }
    frame.origin_      = Cartesian(profile.front().Controls().front());
    double      extent = 0., scale = 0.;
    std::size_t count = 0;
    for (const auto& curve : profile) {
        const auto row = curve.Controls();
        count += row.size();
        if (count > 16384 || row.size() < 2 || !curve.Space().IsClamped()) {
            return false;
        }
        for (const auto p : row) {
            if (!(p.w > 0.)) {
                return false;
            }
            const auto q      = Cartesian(p);
            const auto d      = q - frame.origin_;
            const auto length = glm::length(d);
            if (!(std::isfinite(length) &&
                  std::max({std::abs(q.x), std::abs(q.y), std::abs(q.z)}) <= 1.e9)) {
                return false;
            }
            scale = std::max(scale, glm::length(q));
            if (length > extent) {
                extent    = length;
                frame.du_ = d / extent;
            }
        }
    }
    epsilon = 128. * std::numeric_limits<double>::epsilon() * std::max(extent, scale);
    if (!(extent > epsilon)) {
        return false;
    }
    double altitude = 0.;
    Point  normal{};
    for (const auto& curve : profile) {
        for (const auto p : curve.Controls()) {
            const auto cross  = glm::cross(frame.du_, Cartesian(p) - frame.origin_);
            const auto length = glm::length(cross);
            if (length > altitude) {
                altitude = length;
                normal   = cross / length;
            }
        }
    }
    const auto along = glm::dot(normal, direction);
    if (!(altitude > epsilon && std::abs(along) > 1.e-12)) {
        return false;
    }
    if (along < 0.) {
        normal = -normal;
    }
    frame.dv_ = glm::normalize(glm::cross(normal, frame.du_));
    for (const auto& curve : profile) {
        for (const auto p : curve.Controls()) {
            if (std::abs(glm::dot(normal, Cartesian(p) - frame.origin_)) > epsilon) {
                return false;
            }
        }
    }
    return true;
}

/**
 * @brief Separates complete loops without inserting implicit gap-closing edges.
 * @param profile Spatial input in chain order.
 * @param epsilon Endpoint tolerance from the common plane.
 * @param pieces Receives normalized spans.
 * @param offsets Receives loop starts and one final sentinel.
 * @return True for one exterior and up to 64 subsequent loops.
 */
bool Chains(
    std::span<const Curve> profile,
    double                 epsilon,
    std::vector<Curve>&    pieces,
    std::vector<unsigned>& offsets) {
    offsets.push_back(0);
    for (const auto& curve : profile) {
        if (curve.Controls().size() == curve.Space().Degree() + 1) {
            if (!Append(curve, epsilon, 12, pieces)) {
                return false;
            }
        } else {
            const auto spans = curve.BezierPieces();
            if (spans.empty()) {
                return false;
            }
            for (const auto& span : spans) {
                if (!Append(span, epsilon, 12, pieces)) {
                    return false;
                }
            }
        }
    }

    /*
     * A two-edge lens needs a third corner for the cap triangulation.
     * Split one curved side exactly, retaining both native parameter ranges.
     */
    for (unsigned i = 0; i < pieces.size(); ++i) {
        const auto start = offsets.back();
        const auto end   = Cartesian(pieces[i].Controls().back());
        if (glm::distance(end, Cartesian(pieces[start].Controls().front())) <= epsilon) {
            if (i == start || offsets.size() > 65) {
                return false;
            }
            if (i == start + 1) {
                const auto k = pieces[start].Controls().size() > 2 ? start : i;
                if (pieces[k].Controls().size() == 2 || pieces.size() >= 4096) {
                    return false;
                }
                const auto r      = pieces[k].Space().Range();
                auto       halves = pieces[k].Split(std::midpoint(r.x, r.y));
                if (!halves) {
                    return false;
                }
                pieces[k] = std::move(halves->first);
                pieces.insert(pieces.begin() + k + 1, std::move(halves->second));
                ++i;
            }
            offsets.push_back(i + 1);
        } else if (
            i + 1 == pieces.size() ||
            glm::distance(end, Cartesian(pieces[i + 1].Controls().front())) > epsilon) {
            return false;
        }
    }
    return offsets.back() == pieces.size();
}

}
