/**
 * @file rims.cc
 * @brief Joins nested boundary cycles while retaining measured through holes.
 */

#include "repair.h"
#include "closure-plan.h"
#include "components.h"
#include "face-split.h"
#include "tessellation/face-bridges.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace XOS::TS::SoupDoctor::Detail {
namespace {

using XOS::TS::Detail::Contour;

/**
 * @brief Describes a provisional lid using only its measured rim and incident walls.
 */
struct Rim {
    /**
     * @brief Mean rim position, used as a local origin for the projected predicates.
     */
    Point center_{};

    /**
     * @brief Unit normal following the cap winding.
     */
    Point normal_{};

    /**
     * @brief Magnitude of twice the vector area, used to order nested openings.
     */
    double area_ = 0;

    /**
     * @brief Largest distance from the local origin to a corner.
     */
    double radius_ = 0;

    /**
     * @brief Signed advance from adjacent wall samples to the opening.
     */
    double advance_ = 0;

    /**
     * @brief Index of the closest containing rim, or UINT32_MAX for a root.
     */
    uint32_t parent_ = UINT32_MAX;
};

/**
 * @brief Computes a translation-stable normal and the spatial search window.
 * @param map Measured positions of the boundary.
 * @param ring Ordered cap corners.
 * @param box Receives padded bounds for nearby rim queries.
 * @return Local frame with zero area for an unusable projection.
 */
Rim Measure(const PolygonMap& map, const Ring& ring, Bounds& box) {
    Rim rim;
    for (auto vertex : ring) {
        rim.center_ += Point(map.points_[vertex]);
        box.Extend(map.points_[vertex]);
    }
    rim.center_ /= double(ring.size());

    auto previous = Point(map.points_[ring.back()]) - rim.center_;
    for (auto vertex : ring) {
        const auto offset = Point(map.points_[vertex]) - rim.center_;
        rim.normal_ += glm::cross(previous, offset);
        rim.radius_ = std::max(rim.radius_, glm::length(offset));
        previous    = offset;
    }
    rim.area_ = glm::length(rim.normal_);
    if (rim.area_ > 0) {
        rim.normal_ /= rim.area_;
    }
    /*
     * Search beyond the fit threshold so a steep step can be reported as
     * uncertain rather than silently producing two competing lids.
     */
    box.low_ -= rim.radius_;
    box.high_ += rim.radius_;
    return rim;
}

/**
 * @brief Tests projected containment for a pair of oppositely oriented rims.
 * @param map Positions of the two rings.
 * @param outer Larger boundary in cap order.
 * @param inner Smaller boundary in cap order.
 * @param rim Outer local frame.
 * @return True when a representative inner corner projects inside the outer cycle.
 */
bool Contains(const PolygonMap& map, const Ring& outer, const Ring& inner, const Rim& rim) {
    /*
     * Project along the area normal. An oblique working plane must not turn
     * the height difference between the two rims into a lateral displacement.
     */
    const Point reference = std::abs(rim.normal_.x) < .8 ? Point(1, 0, 0) : Point(0, 1, 0);
    const Point u         = glm::cross(rim.normal_, reference);
    const Point v         = glm::cross(rim.normal_, u);
    const Point origin    = map.points_[inner.front()];
    const auto  project   = [&](uint32_t vertex) {
        const auto relative = Point(map.points_[vertex]) - origin;
        return glm::dvec2(glm::dot(relative, u), glm::dot(relative, v));
    };
    bool inside   = false;
    auto previous = project(outer.back());
    for (auto vertex : outer) {
        const auto next = project(vertex);
        if ((previous.y > 0) != (next.y > 0) &&
            ((previous.x * next.y > next.x * previous.y) == (next.y > previous.y))) {
            inside = !inside;
        }
        previous = next;
    }
    return inside;
}

/**
 * @brief Extends corresponding wall edges into an annular strip of simple quads.
 * @param map Candidate positions.
 * @param outer Exterior cycle in cap order.
 * @param inner Interior cycle in opposite order.
 * @param frame Local frame of the outer rim.
 * @param patches Receives all quads together only after checking the full correspondence.
 * @return False for differing sample counts, twists or folded patches.
 */
bool MakeStrip(
    const PolygonMap&     map,
    const Ring&           outer,
    const Ring&           inner,
    const Rim&            frame,
    std::vector<Polygon>& patches) {
    if (inner.size() != outer.size()) {
        return false;
    }
    /*
     * Match the cyclic origin by position. Convex projected turns on every
     * quad rule out a bridge that doubles back into the bore or the wall.
     */
    const auto point  = [&](uint32_t id) { return Point(map.points_[id]); };
    const auto anchor = std::ranges::min_element(inner, {}, [&](auto id) {
        auto delta = point(id) - point(outer.front());
        delta -= frame.normal_ * glm::dot(delta, frame.normal_);
        return glm::dot(delta, delta);
    });
    const auto count  = outer.size();
    size_t     k      = anchor - inner.begin();
    const auto start  = patches.size();
    for (size_t i = 0; i < count; ++i) {
        const auto previous = k ? k - 1 : count - 1;
        Ring       quad{outer[i], outer[(i + 1) % count], inner[previous], inner[k]};
        for (size_t j = 0; j < 4; ++j) {
            const auto a = point(quad[j]), b = point(quad[(j + 1) % 4]),
                       c = point(quad[(j + 2) % 4]);
            if (glm::dot(glm::cross(b - a, c - b), frame.normal_) <= 0) {
                patches.resize(start);
                return false;
            }
        }
        patches.push_back({UINT32_MAX, std::move(quad)});
        k = previous;
    }
    return true;
}

/**
 * @brief Partitions an irregular patch with holes into simple rings using visible chords.
 * @param map Measured coordinates, unchanged by the partition.
 * @param firstCap Initial provisional cap index.
 * @param outer Exterior cycle.
 * @param children Direct interior cycles in local cap numbering.
 * @param normal Unit normal of the projected material side.
 * @param patches Receives simple faces in original vertex numbering.
 * @return False when the projected region has no valid bridge.
 */
bool Partition(
    const PolygonMap&     map,
    size_t                firstCap,
    const Ring&           outer,
    const Ring&           children,
    const Point&          normal,
    std::vector<Polygon>& patches) {
    /*
     * Promote only boundary positions to double precision. The partitioner
     * uses contiguous local indices and never sees the rest of the mesh.
     */
    std::vector<Point> points;
    Ring               vertices;
    const auto         compact = [&](const Ring& loop) {
        Contour contour;
        contour.reserve(loop.size());
        for (auto vertex : loop) {
            contour.push_back(vertices.size());
            vertices.push_back(vertex);
            points.emplace_back(map.points_[vertex]);
        }
        return contour;
    };
    auto                 outline = compact(outer);
    std::vector<Contour> holes;
    for (auto child : children) {
        holes.push_back(compact(map.polygons_[firstCap + child].ring_));
    }
    try {
        for (const auto& face :
             XOS::TS::Detail::SplitBridges(points, std::move(outline), std::move(holes), normal)) {
            Ring ring;
            for (auto id : face) {
                ring.push_back(vertices[id]);
            }
            patches.push_back({UINT32_MAX, std::move(ring)});
        }
    } catch (const std::domain_error&) {
        return false;
    }
    return true;
}

/**
 * @brief Tests a shared lip using the same orientation criteria for both workflows.
 * @param map Original positions.
 * @param firstCap First provisional cap.
 * @param outer Exterior loop.
 * @param children Interior loops in local cap numbering.
 * @param frame Projection of the exterior rim.
 * @param patches Accumulated checked patches. A rejected join keeps all earlier entries.
 * @param clip Reusable checked splitter.
 * @param triangles Scratch indices.
 * @return False on a folded or incomplete projection.
 */
bool Join(
    const PolygonMap&     map,
    size_t                firstCap,
    const Ring&           outer,
    const Ring&           children,
    const Rim&            frame,
    std::vector<Polygon>& patches,
    FaceSplit&            clip,
    Ring&                 triangles) {
    const auto start = patches.size();
    if ((children.size() != 1 ||
         !MakeStrip(
             map, outer, map.polygons_[firstCap + children.front()].ring_, frame, patches)) &&
        !Partition(map, firstCap, outer, children, frame.normal_, patches)) {
        patches.resize(start);
        return false;
    }
    /*
     * A projected corner inside the outline only nominates a candidate.
     * Require every emitted triangle to advance in the same direction,
     * including chords produced by the irregular partitioner. A folded
     * projection must not be cleaned up later by cutting off the bore.
     */
    for (size_t face = start; face < patches.size(); ++face) {
        const auto& ring = patches[face].ring_;
        clip.Split(map.points_, ring, triangles);
        if (triangles.size() != 3 * (ring.size() - 2)) {
            patches.resize(start);
            return false;
        }
        for (size_t k = 0; k < triangles.size(); k += 3) {
            const Point a = map.points_[triangles[k]];
            const Point b = map.points_[triangles[k + 1]];
            const Point c = map.points_[triangles[k + 2]];
            if (glm::dot(glm::cross(b - a, c - a), frame.normal_) <= 0) {
                patches.resize(start);
                return false;
            }
        }
    }
    return true;
}

}

/**
 * @brief Connects chosen contours without the automatic height heuristic.
 * @param map Candidate positions and provisional cap rings.
 * @param firstCap First provisional cap.
 * @param outer Outer cycle relative to firstCap.
 * @param children Inner cycles relative to firstCap.
 * @param patches Receives simple faces on success.
 * @return False on incompatible winding, containment or patch geometry.
 */
bool JoinSelected(
    const PolygonMap&     map,
    size_t                firstCap,
    uint32_t              outer,
    const Ring&           children,
    std::vector<Polygon>& patches) {
    Bounds      box;
    const auto& loop  = map.polygons_[firstCap + outer].ring_;
    const auto  frame = Measure(map, loop, box);
    for (auto child : children) {
        Bounds      bounds;
        const auto& hole  = map.polygons_[firstCap + child].ring_;
        const auto  inner = Measure(map, hole, bounds);
        if (inner.area_ >= frame.area_ || glm::dot(inner.normal_, frame.normal_) >= 0 ||
            !Contains(map, loop, hole, frame)) {
            return false;
        }
    }
    FaceSplit clip;
    Ring      triangles;
    return !children.empty() &&
           Join(map, firstCap, loop, children, frame, patches, clip, triangles);
}

/**
 * @brief Replaces provisional nested lids using component incidence and depth parity.
 * @param map Independent candidate with one provisional cap per simple opening.
 * @param firstCap First provisional cap index.
 * @param details Records accepted inner rims and actual patch valences.
 * @return False when a candidate annulus cannot be partitioned.
 */
bool BridgeRims(PolygonMap& map, size_t firstCap, RepairDetails& details) {
    const auto count = map.polygons_.size() - firstCap;
    const auto loop  = [&](uint32_t i) -> const Ring& { return map.polygons_[firstCap + i].ring_; };
    std::vector<Rim>    rims(count);
    std::vector<Bounds> boxes(count);
    Ring                owner(map.points_.size(), UINT32_MAX);
    for (uint32_t i = 0; i < count; ++i) {
        rims[i] = Measure(map, loop(i), boxes[i]);
        for (auto vertex : loop(i)) {
            owner[vertex] = i;
        }
    }

    /*
     * A tapered sleeve open at both ends has opposed cap normals too.
     * Its incident walls approach the two ends in opposite directions.
     * Keep separate parts and opposite ends out of the same patch.
     */
    Components components(map.points_.size());
    const auto advance = [&](uint32_t a, uint32_t b) {
        const auto id = owner[a];
        if (id != UINT32_MAX && id != owner[b]) {
            rims[id].advance_ +=
                glm::dot(Point(map.points_[a]) - Point(map.points_[b]), rims[id].normal_);
        }
    };
    for (size_t face = 0; face < firstCap; ++face) {
        const auto& ring     = map.polygons_[face].ring_;
        auto        previous = ring.back();
        for (auto vertex : ring) {
            components.Join(previous, vertex);
            advance(previous, vertex);
            advance(vertex, previous);
            previous = vertex;
        }
    }

    BoxTree tree;
    tree.Build(boxes);
    bool paired = false;
    for (uint32_t i = 0; i < count; ++i) {
        auto&  inner = rims[i];
        Bounds probe;
        probe.Extend(map.points_[loop(i).front()]);
        tree.Overlap(probe, 0, [&](uint32_t j) {
            const auto& outer = rims[j];
            if (outer.area_ <= inner.area_ || inner.advance_ * outer.advance_ >= 0 ||
                glm::dot(inner.normal_, outer.normal_) > -.95 ||
                components.Find(loop(i).front()) != components.Find(loop(j).front()) ||
                (inner.parent_ != UINT32_MAX && rims[inner.parent_].area_ <= outer.area_)) {
                return;
            }
            if (Contains(map, loop(j), loop(i), outer)) {
                inner.parent_ = j;
                paired        = true;
            }
        });
    }
    if (!paired) {
        return true;
    }

    /*
     * Every even-depth cycle starts a new material patch. Its immediate
     * children are holes. A deeper island therefore keeps its own contour.
     */
    std::vector<Ring> holes(count);
    std::vector<bool> consumed(count);
    for (uint32_t i = 0; i < count; ++i) {
        for (auto j = rims[i].parent_; j != UINT32_MAX; j = rims[j].parent_) {
            consumed[i] = !consumed[i];
        }
        if (consumed[i]) {
            holes[rims[i].parent_].push_back(i);
        }
    }
    FaceSplit            clip;
    Ring                 triangles;
    std::vector<Polygon> patches;
    for (uint32_t i = 0; i < count; ++i) {
        if (consumed[i]) {
            continue;
        }
        const auto& children = holes[i];
        if (children.empty()) {
            patches.push_back(std::move(map.polygons_[firstCap + i]));
            continue;
        }
        /*
         * Widely separated parallel loops can represent unrelated blind
         * ends. Without evidence for a shared rim, retain the input.
         */
        for (auto child : children) {
            const auto height = glm::dot(rims[child].center_ - rims[i].center_, rims[i].normal_);
            if (std::abs(height) > .25 * rims[i].radius_) {
                return false;
            }
        }
        if (!Join(map, firstCap, loop(i), children, rims[i], patches, clip, triangles)) {
            return false;
        }
        details.bridged_rims_ += children.size();
    }
    map.polygons_.resize(firstCap);
    details.cap_sizes_.clear();
    for (auto& patch : patches) {
        details.cap_sizes_.push_back(patch.ring_.size());
        map.polygons_.push_back(std::move(patch));
    }
    return true;
}

}
