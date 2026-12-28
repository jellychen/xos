/**
 * @file fillet-taper.cc
 * @brief Fits the cubic clearance profile of a straight edge between bounded planes.
 * @details Adapted from SolidCraft blend_variable. See solid/NOTICE.
 */
#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "fillet-taper.h"
#include "solid/runtime/work-scope.h"
#include "solid/topo/edge-pick.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {
namespace {
using Point               = glm::dvec3;
constexpr double   kShare = .9;
constexpr unsigned kSpans = 8;

/**
 * @brief Caches a supporting plane and its direction into material.
 */
struct Side {
    /**
     * @brief Immutable local face and its outward and inward unit directions.
     */
    const Boundary& shell_;
    const Face&     face_;
    Point           normal_, into_;

    /**
     * @brief Looks up a shared endpoint without copying the loop.
     * @param index Local use index.
     * @return Position at the start of this directed use.
     */
    Point Vertex(unsigned index) const noexcept {
        return shell_.vertices_[shell_.uses_[index].vertex_];
    }

    /**
     * @brief Checks the contact band by ray crossings with the original clearance.
     * @param p Interior station on the selected edge.
     * @param reach Contact distance in the plane.
     * @param tol Linear clearance including the kernel's minimum.
     * @return True when the band stays in material and touches no other edge.
     */
    bool Fits(Point p, double reach, double tol) const noexcept {
        const auto q     = p + reach * into_;
        const auto delta = q - p;
        const auto len   = glm::length(delta);
        if (!(len > tol && std::isfinite(len))) {
            return false;
        }
        const auto x = delta / len, y = glm::cross(normal_, x);
        bool       inside = false;
        for (unsigned l = face_.first_; l < face_.first_ + face_.size_; ++l) {
            const auto& ring = shell_.loops_[l];
            for (unsigned h = ring.first_; h < ring.first_ + ring.size_; ++h) {
                const auto a = Vertex(h) - p, b = Vertex(shell_.uses_[h].next_) - p;
                const auto ax = glm::dot(a, x), bx = glm::dot(b, x);
                auto       ay = glm::dot(a, y), by = glm::dot(b, y);
                const auto onA = std::abs(ay) <= tol, onB = std::abs(by) <= tol;
                if ((onA && onB && std::max(ax, bx) > tol && std::min(ax, bx) <= len + tol) ||
                    (onA && ax > tol && ax <= len + tol) || (onB && bx > tol && bx <= len + tol)) {
                    return false;
                }
                if (onA) {
                    ay = 0.;
                }
                if (onB) {
                    by = 0.;
                }
                if ((ay > 0.) != (by > 0.)) {
                    const auto hit = ax - ay * (bx - ax) / (by - ay);
                    if (hit > tol && hit <= len + tol) {
                        return false;
                    }
                    if (hit > len) {
                        inside = !inside;
                    }
                }
            }
        }
        return inside;
    }

    /**
     * @brief Resolves the adjacent side leaving the selected endpoint.
     * @param edge Selected edge index.
     * @param vertex Start or end vertex.
     * @param out Outward direction along the edge.
     * @param factor Converts planar reach to radius.
     * @return Zero at an apex, otherwise the transverse limit or no value.
     */
    std::optional<double> End(std::size_t edge, unsigned vertex, Point out, double factor) const {
        for (unsigned l = face_.first_; l < face_.first_ + face_.size_; ++l) {
            const auto& ring = shell_.loops_[l];
            for (unsigned h = ring.first_; h < ring.first_ + ring.size_; ++h) {
                const auto& u = shell_.uses_[h];
                if (u.edge_ == edge) {
                    continue;
                }
                const auto v = shell_.uses_[u.next_].vertex_;
                if (u.vertex_ != vertex && v != vertex) {
                    continue;
                }
                const auto d =
                    shell_.vertices_[v == vertex ? u.vertex_ : v] - shell_.vertices_[vertex];
                const auto lean = glm::dot(glm::normalize(d), out);
                if (lean < -1.e-9) {
                    return 0.;
                }
                if (!(lean <= 1.e-9)) {
                    return {};
                }
                return glm::dot(d, into_) * factor;
            }
        }
        return {};
    }
};
}

/**
 * @brief Samples the available band at clamped cubic Greville positions.
 * @param body Original planar solid.
 * @param pick Point selecting a finite edge.
 * @param radius Positive nominal radius.
 * @return Oriented profile or no value for an unverified clearance.
 */
std::optional<FilletTaper> FilletTaper::Fit(const Body& body, Point pick, double radius) {
    if (!(radius > 1.e-6 && radius < 1.e6 && std::isfinite(glm::length(pick))) || !body ||
        body.Shell().geometry_ || body.Shell().seams_ || WorkScope::Cancelled()) {
        return {};
    }
    const auto bounds = body.Bounds();
    const auto hit    = NearestEdge(body, pick);
    if (!bounds || !hit) {
        return {};
    }
    const auto size = glm::length(bounds->second - bounds->first);
    if (!(hit->distance_ <= .05 * size + 1.e-3)) {
        return {};
    }
    const auto& shell = body.Shell();
    const auto  pair  = shell.edges_[hit->edge_];
    const auto  begin = shell.uses_[pair.x].vertex_, end = shell.uses_[pair.y].vertex_;
    const auto  p = shell.vertices_[begin], q = shell.vertices_[end];
    const auto  axis = glm::normalize(q - p);
    const auto  side = [&](unsigned h, Point direction) {
        const auto& face = shell.faces_[shell.loops_[shell.uses_[h].loop_].face_];
        const auto  n    = glm::normalize(glm::cross(face.plane_.du_, face.plane_.dv_));
        return Side{shell, face, n, glm::normalize(glm::cross(n, direction))};
    };
    const std::array sides{side(pair.x, axis), side(pair.y, -axis)};
    const auto&      a   = sides[0];
    const auto&      b   = sides[1];
    const auto       phi = std::acos(std::clamp(glm::dot(a.into_, b.into_), -1., 1.));
    const auto       sa = glm::dot(a.normal_, b.into_), sb = glm::dot(b.normal_, a.into_);
    if (!(phi > 1.e-3 && phi < std::numbers::pi - 1.e-3 &&
          ((sa < -1.e-9 && sb < -1.e-9) || (sa > 1.e-9 && sb > 1.e-9)))) {
        return {};
    }
    const double factor = std::tan(.5 * phi);
    const auto   limit  = [&](unsigned vertex, Point out) -> std::optional<double> {
        double r = radius;
        for (const auto& bound : sides) {
            const auto space = bound.End(hit->edge_, vertex, out, factor);
            if (!space) {
                return {};
            }
            if (*space == 0.) {
                return 0.;
            }
            r = std::min(r, kShare * *space);
        }
        return r;
    };
    const auto left = limit(begin, -axis), right = limit(end, axis);
    if (!left || !right || (*left == 0. && *right == 0.)) {
        return {};
    }
    const auto                     tol       = std::max(size * 1.e-7, 1.e-9);
    const auto                     clearance = std::max(tol, 4.e-6);
    std::array<double, kSpans + 7> knots{};
    for (unsigned i = 1; i < kSpans; ++i) {
        knots[i + 3] = double(i) / kSpans;
    }
    std::fill_n(knots.end() - 4, 4, 1.);
    std::array<double, kSpans + 3> radii{};
    radii.front() = *left;
    radii.back()  = *right;
    for (unsigned i = 1; i + 1 < radii.size(); ++i) {
        if (WorkScope::Cancelled()) {
            return {};
        }
        const double u       = (knots[i + 1] + knots[i + 2] + knots[i + 3]) / 3.;
        const auto   station = p + (q - p) * u;
        const auto   fits    = [&](double r) {
            return a.Fits(station, r / factor, clearance) && b.Fits(station, r / factor, clearance);
        };
        double lo = 0., hi = radius / kShare;
        if (fits(hi)) {
            lo = hi;
        }
        while (hi - lo > tol) {
            const auto mid = (lo + hi) / 2.;
            if (!(lo < mid && mid < hi)) {
                return {};
            }
            if (fits(mid)) {
                lo = mid;
            } else {
                hi = mid;
            }
        }
        radii[i] = kShare * lo;
    }
    auto spline = RadiusSpline::Create(3, knots, radii);
    if (!spline || WorkScope::Cancelled()) {
        return {};
    }
    return FilletTaper{p, std::move(*spline)};
}
}
