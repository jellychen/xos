/**
 * @file shells.cc
 * @brief Distinguishes outer shells, internal cavities and vanishing-volume components.
 */

#include "shells.h"

#include "geometry.h"
#include "base/math/spatial/aabb/box-tree.h"

#include <cmath>
#include <limits>
#include <numbers>

namespace XOS::TS::Surface::Doctor::Detail {

namespace {

/**
 * @brief Integrates one oriented polygon by a signed fan relative to a local origin.
 * @param mesh Closed source surface.
 * @param face Live polygon whose perimeter determines the sign.
 * @param origin Local origin or a query point on a different, disjoint shell.
 * @param angle Integrate solid angle instead of six times the oriented volume.
 * @return Signed angular measure or six times the oriented volume contribution.
 */
double Integrate(const Mesh& mesh, Face face, const glm::dvec3& origin, bool angle) {
    const auto first = mesh.GetHalfedge(face);
    const auto point = [&](Halfedge side) { return Position(mesh, mesh.ToVertex(side)) - origin; };
    const auto a     = point(first);
    auto       side  = mesh.NextHalfedge(first);
    auto       b     = point(side);
    double     total = 0;
    for (side = mesh.NextHalfedge(side); side != first; side = mesh.NextHalfedge(side)) {
        const auto   c         = point(side);
        const double numerator = glm::dot(a, glm::cross(b, c));
        if (angle) {
            const double x = glm::length(a), y = glm::length(b), z = glm::length(c);
            const double denominator =
                x * y * z + glm::dot(a, b) * z + glm::dot(b, c) * x + glm::dot(c, a) * y;
            total += 2 * std::atan2(numerator, denominator);
        } else {
            total += numerator;
        }
        b = c;
    }
    return total;
}

}

/**
 * @brief Extracts edge-connected closed components without touching user properties.
 * @param mesh Closed manifold whose face loops and opposite owners are valid.
 */
Shells::Shells(const Mesh& mesh) : labels_(mesh.FacesSize(), SIZE_MAX) {
    for (auto seed : mesh.Faces()) {
        if (labels_[seed.Index()] != SIZE_MAX) {
            continue;
        }
        const auto index     = faces_.size();
        auto&      component = faces_.emplace_back();
        auto&      bounds    = bounds_.emplace_back();
        const auto origin    = Position(mesh, mesh.ToVertex(mesh.GetHalfedge(seed)));
        component.push_back(seed);
        labels_[seed.Index()] = index;
        double volume         = 0;
        for (size_t i = 0; i < component.size(); ++i) {
            const auto face = component[i];
            volume += Integrate(mesh, face, origin, false);
            for (auto h : mesh.Halfedges(face)) {
                bounds.Extend(Position(mesh, mesh.ToVertex(h)));
                const auto other = mesh.GetFace(mesh.OppositeHalfedge(h));
                if (labels_[other.Index()] == SIZE_MAX) {
                    labels_[other.Index()] = index;
                    component.push_back(other);
                }
            }
        }
        volumes_.push_back(volume / 6);
    }
}

/**
 * @brief Uses containment parity to preserve inward-facing cavity walls.
 * @param mesh Closed, contact-free candidate surface.
 * @param report Receives zero-volume shell representatives and faces requiring reversal.
 */
void CheckShells(const Mesh& mesh, Report& report) {
    const Shells             shells(mesh);
    XOS::TS::Detail::BoxTree tree;
    if (shells.faces_.size() > 1) {
        tree.Build(shells.bounds_);
    }
    for (size_t i = 0; i < shells.faces_.size(); ++i) {
        const auto&  component = shells.faces_[i];
        const auto&  bounds    = shells.bounds_[i];
        const auto   volume    = shells.volumes_[i];
        const auto   extent    = bounds.high_ - bounds.low_;
        const double threshold = std::max(
            report.length_ * report.area_,
            64 * std::numeric_limits<double>::epsilon() * extent.x * extent.y * extent.z);
        if (!std::isfinite(volume) || std::abs(volume) <= threshold) {
            report.zero_volume_shells_.push_back(component.front());
            continue;
        }

        /*
         * A compact shell contained in the open interior of another must be
         * strictly inside all three bounds. Equal extrema occur on coplanar
         * caps of disjoint islands. A signed fan of a concave cap can cover
         * an exterior query there and make atan2 choose the wrong branch.
         */
        size_t depth = 0;
        tree.Overlap(bounds, 0, [&](uint32_t j) {
            const auto& other = shells.bounds_[j];
            if (i == j || glm::any(glm::lessThanEqual(bounds.low_, other.low_)) ||
                glm::any(glm::greaterThanEqual(bounds.high_, other.high_))) {
                return;
            }
            const auto query = Position(mesh, mesh.ToVertex(mesh.GetHalfedge(component.front())));
            double     angle = 0;
            for (auto face : shells.faces_[j]) {
                angle += Integrate(mesh, face, query, true);
            }
            depth += std::abs(angle) > 2 * std::numbers::pi;
        });
        if ((volume < 0) != (depth % 2 == 1)) {
            report.reversed_faces_.insert(
                report.reversed_faces_.end(), component.begin(), component.end());
        }
    }
    std::sort(report.reversed_faces_.begin(), report.reversed_faces_.end());
}

}
