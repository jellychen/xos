/**
 * @file plane-regions.cc
 * @brief Extracts ordered planar contours from polyhedral snapshots.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "plane-regions.h"

#include "body-query.h"
#include "face-index.h"
#include "solid/sketch/proximity.h"
#include "solid/split/plane-cut.h"
#include "solid/split/sheet.h"

#include <algorithm>
#include <cmath>

#include <glm/geometric.hpp>

namespace XOS::TS::Solid {
namespace {

using Ring = std::vector<glm::dvec2>;
using Key  = std::array<double, 4>;

constexpr double kAngular = 1.e-9;

/**
 * @brief Checks the metric assumptions shared by projection and height tests.
 * @param plane World reference frame.
 * @return True for finite orthonormal frames.
 */
bool ValidFrame(const PlaneForm& plane) noexcept {
    return std::isfinite(glm::length(plane.origin_)) &&
           std::abs(glm::length(plane.du_) - 1.) <= 1.e-12 &&
           std::abs(glm::length(plane.dv_) - 1.) <= 1.e-12 &&
           std::abs(glm::dot(plane.du_, plane.dv_)) <= 1.e-12;
}

/**
 * @brief Uses rounded grid cells before exact coordinates to order vertices.
 * @param p Projected point.
 * @param tolerance Positive grid pitch.
 * @return Canonical order key.
 */
Key PointKey(glm::dvec2 p, double tolerance) noexcept {
    return {std::round(p.x / tolerance), std::round(p.y / tolerance), p.x, p.y};
}

/**
 * @brief Normalizes orientation, starting vertices and hole order.
 * @param region Projected face or closed section.
 * @param tolerance Positive grid pitch.
 * @return False for a collapsed or nonfinite contour.
 */
bool Canonical(Region& region, double tolerance) {
    const auto key   = [&](glm::dvec2 p) { return PointKey(p, tolerance); };
    const auto order = [&](Ring& ring, bool outer) {
        if (ring.size() < 3) {
            return false;
        }
        double area = 0.;
        for (std::size_t i = 2; i < ring.size(); ++i) {
            const auto a = ring[i - 1] - ring.front(), b = ring[i] - ring.front();
            area += a.x * b.y - a.y * b.x;
        }
        if (!std::isfinite(area) || area == 0.) {
            return false;
        }
        if ((area > 0.) != outer) {
            std::ranges::reverse(ring);
        }
        std::rotate(ring.begin(), std::ranges::min_element(ring, {}, key), ring.end());
        return true;
    };
    if (!order(region.outer_, true)) {
        return false;
    }
    for (auto& hole : region.holes_) {
        if (!order(hole, false)) {
            return false;
        }
    }
    std::ranges::sort(region.holes_, {}, [&](const Ring& ring) { return key(ring.front()); });
    return true;
}

/**
 * @brief Identifies section runs already represented by a flush face.
 * @param cap Closed section extracted from the cut.
 * @param faces Faces in the tolerance slab.
 * @param tolerance Absolute edge distance.
 * @return True when covered, false when independent, no value for partial coverage.
 */
std::optional<bool>
CoveredByFaces(const Region& cap, std::span<const Region> faces, double tolerance) {
    if (faces.empty()) {
        return false;
    }
    const auto onBoundary = [&](glm::dvec2 point) {
        const auto touches = [&](const Ring& ring) {
            auto a = ring.back();
            for (auto b : ring) {
                const auto distance = SegmentDistance(PlanarLine{a, b}, point);
                if (distance && *distance <= tolerance) {
                    return true;
                }
                a = b;
            }
            return false;
        };
        return std::ranges::any_of(faces, [&](const Region& r) {
            return touches(r.outer_) || std::ranges::any_of(r.holes_, touches);
        });
    };
    std::optional<bool> covered;
    for (std::size_t i = 0; i <= cap.holes_.size(); ++i) {
        const auto& ring = i ? cap.holes_[i - 1] : cap.outer_;
        auto        a    = ring.back();
        for (auto b : ring) {
            const bool hit = onBoundary(a + (b - a) * .5);
            if (covered && hit != *covered) {
                return {};
            }
            covered = hit;
            a       = b;
        }
    }
    return covered;
}

/**
 * @brief Projects each directed use once, preserving hole ownership.
 * @param body Immutable snapshot.
 * @param face Source face index.
 * @param plane World reference frame.
 * @param tolerance Canonical grid pitch.
 * @return Oriented planar region or no value for a collapsed projection.
 */
std::optional<Region>
Project(const Body& body, std::size_t face, const PlaneForm& plane, double tolerance) {
    Region result;
    result.frame_     = plane;
    const auto& shell = body.Shell();
    for (const auto& loop : body.FaceLoops(face)) {
        auto& ring = result.outer_.empty() ? result.outer_ : result.holes_.emplace_back();
        ring.reserve(loop.size_);
        for (const auto& use : std::span(shell.uses_).subspan(loop.first_, loop.size_)) {
            const auto delta = shell.vertices_[use.vertex_] - plane.origin_;
            ring.emplace_back(glm::dot(delta, plane.du_), glm::dot(delta, plane.dv_));
        }
    }
    if (!Canonical(result, tolerance)) {
        return {};
    }
    return result;
}

}

/**
 * @brief Reads polyhedral faces with all vertices on a plane within tolerance.
 * @param plane Orthonormal reference plane.
 * @param tolerance Positive absolute distance.
 * @return Ordered face records or no value on an unsupported or ambiguous face.
 */
std::optional<std::vector<PlanarFaceOn>> BodyQuery::PlanarFacesOn(
    const PlaneForm& plane,
    double           tolerance) const {
    if (!index_ || !index_->polygon_bounds_ || !ValidFrame(plane) ||
        !(tolerance > 0. && std::isfinite(tolerance))) {
        return {};
    }
    const auto& body    = index_->body_;
    const auto  n       = glm::cross(plane.du_, plane.dv_);
    const auto  onPlane = [&](const auto& use) {
        const auto delta = body.Shell().vertices_[use.vertex_] - plane.origin_;
        return std::abs(glm::dot(n, delta)) <= tolerance;
    };
    std::vector<PlanarFaceOn> result;
    for (std::size_t i = 0; i < index_->normals_.size(); ++i) {
        if (!std::ranges::all_of(body.FaceEdges(i), onPlane)) {
            continue;
        }
        const auto outward = index_->normals_[i];
        if (!(std::abs(glm::dot(n, outward)) >= 1. - kAngular)) {
            return {};
        }
        auto region = Project(body, i, plane, tolerance);
        if (!region) {
            return {};
        }
        result.push_back({i, outward, {}});
        result.back().regions_.push_back(std::move(*region));
    }
    return result;
}

/**
 * @brief Groups polyhedral faces by alignment with a reference plane.
 * @param plane Orthonormal reference plane.
 * @return Parallel profiles, wall and oblique counts or no value on failure.
 */
std::optional<ParallelFaceSet> BodyQuery::ParallelFaces(const PlaneForm& plane) const {
    if (!index_ || !index_->polygon_bounds_ || !ValidFrame(plane)) {
        return {};
    }
    const auto& [low, high] = *index_->polygon_bounds_;
    const double size       = glm::distance(low, high);
    if (!std::isfinite(size)) {
        return {};
    }
    ParallelFaceSet result;
    result.tolerance_ = std::max(size, 1.) * 1.e-7 * 10.;
    const auto n      = glm::cross(plane.du_, plane.dv_);
    for (std::size_t i = 0; i < index_->normals_.size(); ++i) {
        const double dot = glm::dot(n, index_->normals_[i]);
        if (std::abs(dot) >= 1. - kAngular) {
            const double level  = glm::dot(index_->Plane(i)->origin_ - plane.origin_, n);
            auto         region = Project(index_->body_, i, plane, result.tolerance_);
            if (!region || !std::isfinite(level)) {
                return {};
            }
            result.faces_.push_back({{}, level, dot > 0.});
            result.faces_.back().regions_.push_back(std::move(*region));
        } else if (std::abs(dot) <= kAngular) {
            ++result.walls_;
        } else {
            ++result.other_;
        }
    }
    return result;
}

/**
 * @brief Extracts polygonal cross sections, including holes and flush faces.
 * @param plane Orthonormal section frame.
 * @param tolerance Positive absolute distance.
 * @return Canonical filled regions, empty for a miss or no value for unresolved topology.
 */
std::optional<std::vector<Region>> BodyQuery::PlaneSectionRegions(
    const PlaneForm& plane,
    double           tolerance) const {
    auto flush = PlanarFacesOn(plane, tolerance);
    if (!flush) {
        return {};
    }
    std::vector<Region> result;
    for (auto& face : *flush) {
        result.push_back(std::move(face.regions_.front()));
    }
    /*
     * Only the negative partition contributes oriented section edges.
     * Avoid constructing either new solid or retaining discarded positive faces.
     */
    Detail::PlaneCut cut;
    const auto&      body = index_->body_;
    if (cut.Prepare(body.Shell(), plane)) {
        Detail::Contours        contours(cut.points_);
        std::vector<PlanarFace> back, front;
        for (std::size_t i = 0; i < index_->normals_.size(); ++i) {
            front.clear();
            if (!cut.Partition(body, i, contours, back, &front)) {
                return {};
            }
        }
        const auto first = back.size();
        if (!cut.AppendCaps(contours, back)) {
            return {};
        }
        for (auto i = first; i < back.size(); ++i) {
            auto cap = Detail::ProjectFace(cut.points_, back[i], plane);
            if (!Canonical(cap, tolerance)) {
                return {};
            }
            const auto covered =
                CoveredByFaces(cap, std::span(result).first(flush->size()), tolerance);
            if (!covered) {
                return {};
            }
            if (!*covered) {
                result.push_back(std::move(cap));
            }
        }
    } else if (!cut.missed_) {
        return {};
    }
    std::ranges::sort(
        result, {}, [&](const Region& r) { return PointKey(r.outer_.front(), tolerance); });
    return result;
}

}
