/**
 * @file flush-contact.cc
 * @brief Finds back-to-back planar contact through interior and boundary probes.
 * @details Adapted from SolidCore flush_contact.rs and USD BRep SmLine. See solid/NOTICE.
 */

#include "contact-face.h"

#include "solid/curve/crossings.h"
#include "solid/curve/segment-intersection.h"
#include "solid/topo/edge-bounds.h"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {
namespace {

using Detail::ContactFace;
using Detail::FaceBox;
using Point = glm::dvec3;

/**
 * @brief One edge in its increasing native parameter direction.
 */
struct ContactEdge {
    /**
     * @brief Spatial enclosure, endpoints and optional spline.
     */
    FaceBox      box_;
    SpatialLine  ends_;
    const Curve* curve_;

    /**
     * @brief Reads the two limits in native parameter units.
     * @return Increasing interval.
     */
    [[nodiscard]] glm::dvec2 Range() const noexcept {
        return curve_ ? curve_->Space().Range() : glm::dvec2(0., 1.);
    }
};

/**
 * @brief Tests Euclidean box separation without squaring the tolerance.
 * @param a Source bounds.
 * @param b Destination bounds.
 * @param tolerance Maximum allowed separation.
 * @return True if the two boxes cannot be ruled out.
 */
bool Near(const FaceBox& a, const FaceBox& b, double tolerance) {
    const auto delta = glm::max(glm::max(a.low_ - b.high_, b.low_ - a.high_), Point{});
    return glm::length(delta) <= tolerance;
}

/**
 * @brief Projects onto the destination plane before classifying the open trim.
 * @param face Destination face.
 * @param center Area centroid of the destination.
 * @param point Source location.
 * @return Whether the projection is strictly interior.
 */
std::optional<bool> Inside(const ContactFace& face, Point center, Point point) {
    return face.Interior(point - face.normal_ * glm::dot(face.normal_, point - center));
}

/**
 * @brief Tries the centroid, then constant V and constant U lines in source order.
 * @param face Planar face to sample.
 * @param center Its area centroid, which may lie inside a hole.
 * @param probe First strictly interior sample, empty when none exists.
 * @return False if the trim cannot be evaluated.
 */
bool InteriorProbe(const ContactFace& face, Point center, std::optional<Point>& probe) {
    const auto inside = Inside(face, center, center);
    if (!inside) {
        return false;
    }
    if (*inside) {
        probe = center;
        return true;
    }
    std::vector<double> cuts;
    for (unsigned fixed : {1u, 0u}) {
        for (unsigned j = 0; j < 20; ++j) {
            const double t     = j / 21.;
            const double level = (1. - t) * face.low_[fixed] + t * face.high_[fixed];
            if (!face.Slice(fixed, level, cuts)) {
                return false;
            }
            for (std::size_t i = 0; i < cuts.size(); i += 2) {
                glm::dvec2 uv;
                uv[fixed]     = level;
                uv[1 - fixed] = std::midpoint(cuts[i], cuts[i + 1]);
                const auto p =
                    face.frame_.origin_ + uv.x * face.frame_.du_ + uv.y * face.frame_.dv_;
                const auto valid = Inside(face, center, p);
                if (!valid) {
                    return false;
                }
                if (*valid) {
                    probe = p;
                    return true;
                }
            }
        }
    }
    return true;
}

/**
 * @brief Borrows spatial curves and bounds them only after interior probes miss.
 * @param face Plane with one or more trim loops.
 * @param out Native edges in loop order.
 * @return True when all endpoints and bounds were resolved.
 */
bool PrepareEdges(const ContactFace& face, std::vector<ContactEdge>& out) {
    const auto& body = face.index_.body_;
    const auto  uses = body.FaceEdges(face.face_);
    out.reserve(uses.size());
    for (const auto& use : uses) {
        const auto box = Detail::EdgeBounds(body, use.edge_);
        const auto a   = body.Shell().EdgePoint(use.edge_, 0.),
                   b   = body.Shell().EdgePoint(use.edge_, 1.);
        if (!box || !a || !b) {
            return false;
        }
        out.push_back({
            {box->first, box->second},
            {        *a,          *b},
            face.Spline(use)
        });
    }
    return true;
}

/**
 * @brief Adds isolated and overlap endpoints strictly inside the source interval.
 * @param a Source edge.
 * @param b Destination edge.
 * @param tolerance Maximum distance between curves.
 * @param cuts Native source parameters.
 * @return True when intersection succeeded.
 */
bool AppendCuts(
    const ContactEdge&   a,
    const ContactEdge&   b,
    double               tolerance,
    std::vector<double>& cuts) {
    const auto range = a.Range();
    const auto add   = [&](double t) {
        if (t > range.x && t < range.y) {
            cuts.push_back(t);
        }
    };
    if (!a.curve_ && !b.curve_) {
        const auto hit = IntersectSegments(a.ends_, b.ends_, tolerance);
        if (!hit) {
            return false;
        }
        const auto   v      = a.ends_[1] - a.ends_[0];
        const double square = glm::dot(v, v);
        if (square > 1.e-24) {
            for (unsigned i = 0; i < hit->count_; ++i) {
                add(glm::dot(hit->points_[i] - a.ends_[0], v) / square);
            }
        }
        return true;
    }
    const auto x = a.curve_ ? std::nullopt : Curve::Line(a.ends_[0], a.ends_[1]);
    const auto y = b.curve_ ? std::nullopt : Curve::Line(b.ends_[0], b.ends_[1]);
    if ((!a.curve_ && !x) || (!b.curve_ && !y)) {
        return false;
    }
    const auto hit = Crossings(a.curve_ ? *a.curve_ : *x, b.curve_ ? *b.curve_ : *y, {}, tolerance);
    if (!hit) {
        return false;
    }
    for (const auto& point : *hit) {
        add(point.parameters_.x);
    }
    return true;
}

/**
 * @brief Tests endpoints and a midpoint between every pair of consecutive crossings.
 * @param source Source edge sequence.
 * @param destination Destination trim curves.
 * @param face Destination face.
 * @param center Area centroid used to project probes.
 * @param tolerance Intersection band.
 * @return True for interior contact, absent for a failed edge query.
 */
std::optional<bool> EdgesEnter(
    std::span<const ContactEdge> source,
    std::span<const ContactEdge> destination,
    const ContactFace&           face,
    Point                        center,
    double                       tolerance) {
    std::vector<double> cuts;
    for (const auto& edge : source) {
        if (!Near(edge.box_, face.box_, tolerance)) {
            continue;
        }
        for (const auto p : edge.ends_) {
            const auto hit = Inside(face, center, p);
            if (hit != false) {
                return hit;
            }
        }
        const auto range = edge.Range();
        cuts.assign({range.x, range.y});
        for (const auto& other : destination) {
            if (Near(edge.box_, other.box_, tolerance) &&
                !AppendCuts(edge, other, tolerance, cuts)) {
                return {};
            }
        }
        std::sort(cuts.begin(), cuts.end());
        const double eps = 1.e-9 * (range.y - range.x);
        for (std::size_t i = 1; i < cuts.size(); ++i) {
            if (cuts[i] - cuts[i - 1] <= eps) {
                continue;
            }
            const double t = .5 * (cuts[i - 1] + cuts[i]);
            const auto   p = edge.curve_
                                 ? edge.curve_->Point(t)
                                 : std::optional((1. - t) * edge.ends_[0] + t * edge.ends_[1]);
            if (!p) {
                return {};
            }
            const auto hit = Inside(face, center, *p);
            if (hit != false) {
                return hit;
            }
        }
    }
    return false;
}

/**
 * @brief Checks both containment directions before intersecting boundary pairs.
 * @param a Tool plane.
 * @param p Tool centroid.
 * @param b Target plane.
 * @param q Target centroid.
 * @param tolerance Matching band.
 * @return Whether the open interiors overlap, absent if the query fails.
 */
std::optional<bool>
Overlap(const ContactFace& a, Point p, const ContactFace& b, Point q, double tolerance) {
    std::optional<Point> probe;
    if (!InteriorProbe(a, p, probe)) {
        return {};
    }
    if (probe) {
        const auto hit = Inside(b, q, *probe);
        if (hit != false) {
            return hit;
        }
    }
    probe.reset();
    if (!InteriorProbe(b, q, probe)) {
        return {};
    }
    if (probe) {
        const auto hit = Inside(a, p, *probe);
        if (hit != false) {
            return hit;
        }
    }
    std::vector<ContactEdge> x, y;
    if (!PrepareEdges(a, x) || !PrepareEdges(b, y)) {
        return {};
    }
    const auto hit = EdgesEnter(x, y, b, q, tolerance);
    return hit != false ? hit : EdgesEnter(y, x, a, p, tolerance);
}

}

/**
 * @brief Returns one original centroid per matching tool face, never the overlap centroid.
 * @param tool Tool snapshot to place against this body.
 * @return At most eight centroids in tool order or no value for a failed evaluation.
 */
std::optional<std::vector<glm::dvec3>> BodyQuery::FlushContactPoints(const BodyQuery& tool) const {
    if (!index_ || !tool.index_) {
        return {};
    }
    std::vector<Point> out;
    const auto         a = index_->Diagonal(), b = tool.index_->Diagonal();
    if (!a || !b || !(*a > 0. && *b > 0.) || std::max(*a, *b) >= 1.e7) {
        return out;
    }
    const double tolerance = std::max(1.e-3, std::max(*a, *b) * 1.e-4);
    std::vector<std::optional<std::pair<double, Point>>> measures(index_->normals_.size());
    for (std::size_t f = 0; f < tool.index_->normals_.size() && out.size() < 8; ++f) {
        const auto source = ContactFace::Read(tool, *tool.index_, f);
        if (!source) {
            continue;
        }
        std::optional<std::pair<double, Point>> area;
        std::optional<bool>                     meets = false;
        const auto                              test  = [&](const FaceBox& box) {
            return meets == false && Near(source->box_, box, tolerance);
        };
        index_->Walk(test, [&](std::size_t i) {
            const auto target = ContactFace::Read(*this, *index_, i);
            if (!target || !(glm::dot(source->normal_, target->normal_) < -1. + 1.e-4) ||
                !Near(source->box_, target->box_, tolerance)) {
                return;
            }
            if (!area) {
                area = source->Properties();
            }
            if (!area || area->first < 1.e-4) {
                return;
            }
            auto& other = measures[i];
            if (!other) {
                other = target->Properties();
            }
            if (!other || other->first < 1.e-4 ||
                !(std::abs(glm::dot(target->normal_, area->second - other->second)) < tolerance)) {
                return;
            }
            meets = Overlap(*source, area->second, *target, other->second, tolerance);
        });
        if (!meets) {
            return {};
        }
        if (*meets) {
            out.push_back(area->second);
        }
    }
    return out;
}

}
