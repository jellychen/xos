/**
 * @file
 * @brief Builds the boundary hierarchy and checks the topology of section polygons.
 */

#include "edge-index.h"
#include "ring-index.h"

#include <set>

#include "ring-area.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace XOS::PrinterSlicer::Detail {

namespace {

/**
 * @brief Simplifies consecutive duplicates and collinear vertices.
 * @param ring Original-coordinate ring with implicit closure.
 */
void Simplify(std::vector<glm::dvec2>& ring) {
    // Keep genuine corners even on short edges near critical mesh planes.
    const auto redundant = [](glm::dvec2 a, glm::dvec2 b, glm::dvec2 c) {
        const auto u = b - a;
        const auto v = c - b;
        return std::abs(Cross(u, v)) <= 1e-9 * glm::length(c - a) && glm::dot(u, v) >= 0.0;
    };

    std::size_t count = 0;
    for (const auto point : ring) {
        if (count > 0 && ring[count - 1] == point) {
            continue;
        }
        while (count >= 2 && redundant(ring[count - 2], ring[count - 1], point)) {
            --count;
        }
        ring[count++] = point;
    }
    if (count > 1 && ring[0] == ring[count - 1]) {
        --count;
    }
    std::size_t first = 0;
    while (count - first >= 3 && redundant(ring[count - 1], ring[first], ring[first + 1])) {
        ++first;
    }
    while (count - first >= 3 && redundant(ring[count - 2], ring[count - 1], ring[first])) {
        --count;
    }
    if (first > 0) {
        std::move(ring.begin() + first, ring.begin() + count, ring.begin());
    }
    ring.resize(count - first);
}

/**
 * @brief Partitions a range of edges by the widest box axis.
 * @param index Hierarchy under construction.
 * @param first First contained edge.
 * @param last One past the final edge.
 * @param node Destination box index.
 */
void BuildBoxes(EdgeIndex& index, std::size_t first, std::size_t last, std::size_t node) {
    auto low  = index.edges_[first].a_;
    auto high = low;
    for (std::size_t i = first; i < last; ++i) {
        const auto& edge = index.edges_[i];
        low              = glm::min(low, glm::min(edge.a_, edge.b_));
        high             = glm::max(high, glm::max(edge.a_, edge.b_));
    }
    index.boxes_[node] = {low, high};
    if (last - first <= 8) {
        return;
    }

    // Split by center to keep both children balanced even for irregular tessellation.
    const int  axis   = high.x - low.x >= high.y - low.y ? 0 : 1;
    const auto middle = first + (last - first) / 2;
    auto       begin  = index.edges_.begin();
    std::nth_element(
        begin + first, begin + middle, begin + last, [axis](const Edge& a, const Edge& b) {
            return a.a_[axis] + a.b_[axis] < b.a_[axis] + b.b_[axis];
        });
    BuildBoxes(index, first, middle, node * 2);
    BuildBoxes(index, middle, last, node * 2 + 1);
}

/**
 * @brief Tests two edges for improper contact, ignoring normal ring adjacency.
 * @param a First edge.
 * @param b Second edge.
 * @return True for crossings, overlaps, or touches across separate rings.
 */
bool Intersects(const Edge& a, const Edge& b) noexcept {
    if (glm::any(glm::greaterThan(glm::min(a.a_, a.b_), glm::max(b.a_, b.b_))) ||
        glm::any(glm::greaterThan(glm::min(b.a_, b.b_), glm::max(a.a_, a.b_)))) {
        return false;
    }
    const auto oa        = Orient(a.a_, a.b_, b.a_);
    const auto ob        = Orient(a.a_, a.b_, b.b_);
    const auto oc        = Orient(b.a_, b.b_, a.a_);
    const auto od        = Orient(b.a_, b.b_, a.b_);
    const auto separates = [](long double x, long double y) {
        return (x > 0 && y > 0) || (x < 0 && y < 0);
    };
    if (separates(oa, ob) || separates(oc, od)) {
        return false;
    }

    // A shared successor endpoint is valid unless the adjacent edges double back.
    // Other equal endpoints would create a repeated vertex and are checked separately.
    if (a.ring_ == b.ring_ && a.b_ == b.a_) {
        return oa == 0 && ob == 0 && glm::dot(a.b_ - a.a_, b.b_ - b.a_) < 0.0;
    }
    if (a.ring_ == b.ring_ && b.b_ == a.a_) {
        return oa == 0 && ob == 0 && glm::dot(a.b_ - a.a_, b.b_ - b.a_) < 0.0;
    }
    return true;
}

}

/**
 * @brief Counts half-open horizontal crossings to the right of a local query point.
 * @param index Layer boundary index.
 * @param point Query position.
 * @param ignoredRing Ring omitted for containment tests.
 * @return True for odd parity.
 */
bool Contains(const EdgeIndex& index, glm::dvec2 point, std::size_t ignoredRing) noexcept {
    bool inside = false;
    VisitEdges(
        index,
        [&](const Bounds& box) {
            return box[1].x > point.x && box[0].y <= point.y && box[1].y > point.y;
        },
        [&](const Edge& edge) {
            if (edge.ring_ != ignoredRing && (edge.a_.y > point.y) != (edge.b_.y > point.y)) {
                const double t = (point.y - edge.a_.y) / (edge.b_.y - edge.a_.y);
                if (std::lerp(edge.a_.x, edge.b_.x, t) > point.x) {
                    inside = !inside;
                }
            }
        });
    return inside;
}

/**
 * @brief Normalizes section rings, checks conflicts, and builds the query hierarchy.
 * @param layer Contours to validate and orient.
 * @param origin Local coordinate origin.
 * @param stop Cooperative cancellation.
 * @param index Destination boundary hierarchy.
 * @return Failure or NONE.
 * @throws std::bad_alloc If index or validation storage cannot be allocated.
 */
SliceError IndexContours(Layer& layer, glm::dvec2 origin, std::stop_token stop, EdgeIndex& index) {
    // Keep signed areas so orientation and net area can be evaluated after nesting.
    std::vector<long double> areas;
    areas.reserve(layer.contours_.size());
    std::vector<bool> reverse;
    reverse.reserve(layer.contours_.size());
    for (std::size_t i = 0; i < layer.contours_.size(); ++i) {
        if (stop.stop_requested()) {
            return {ErrorCode::CANCELLED, "Cancelled while indexing contours."};
        }
        auto& ring = layer.contours_[i].points_;
        for (const auto point : ring) {
            if (!std::isfinite(point.x) || !std::isfinite(point.y) || std::abs(point.x) > 1e6 ||
                std::abs(point.y) > 1e6) {
                return {ErrorCode::INVALID_CONTOUR, "Invalid contour coordinates."};
            }
        }
        Simplify(ring);
        const auto area = TwiceRingArea(ring);
        if (ring.size() < 3 || area == 0) {
            return {ErrorCode::INVALID_CONTOUR, "Contour has no enclosed area."};
        }

        // Reject repeated vertices before the edge test exempts adjacent endpoints.
        std::vector<glm::dvec2> unique(ring);
        std::sort(unique.begin(), unique.end(), [](glm::dvec2 a, glm::dvec2 b) {
            return a.x < b.x || (a.x == b.x && a.y < b.y);
        });
        if (std::adjacent_find(unique.begin(), unique.end()) != unique.end()) {
            return {ErrorCode::INVALID_CONTOUR, "Contour touches itself at a vertex."};
        }

        areas.push_back(area);
        for (std::size_t j = 0; j < ring.size(); ++j) {
            index.edges_.push_back({ring[j] - origin, ring[(j + 1) % ring.size()] - origin, i});
        }
    }
    if (index.edges_.empty()) {
        return {};
    }
    index.boxes_.resize(index.edges_.size() + 2);
    BuildBoxes(index, 0, index.edges_.size(), 1);

    // Check each pair once. The hierarchy avoids comparing distant edges.
    bool invalid = false;
    for (const auto& edge : index.edges_) {
        if (stop.stop_requested()) {
            return {ErrorCode::CANCELLED, "Cancelled while checking contour intersections."};
        }
        const auto low  = glm::min(edge.a_, edge.b_);
        const auto high = glm::max(edge.a_, edge.b_);
        VisitEdges(
            index,
            [&](const Bounds& box) {
                return !invalid && glm::all(glm::lessThanEqual(low, box[1])) &&
                       glm::all(glm::lessThanEqual(box[0], high));
            },
            [&](const Edge& other) {
                if (&edge < &other && Intersects(edge, other)) {
                    invalid = true;
                }
            });
        if (invalid) {
            return {ErrorCode::INVALID_CONTOUR, "Section boundaries cross or touch."};
        }
    }

    long double materialArea = 0.0;
    for (std::size_t i = 0; i < layer.contours_.size(); ++i) {
        auto& contour        = layer.contours_[i];
        contour.sealed_void_ = false;
        contour.hole_        = Contains(index, contour.points_.front() - origin, i);
        const bool flip      = (areas[i] < 0) != contour.hole_;
        materialArea += areas[i] * (flip ? -0.5L : 0.5L);
        reverse.push_back(flip);
        if (flip) {
            std::reverse(contour.points_.begin() + 1, contour.points_.end());
        }
    }
    index.material_area_ = static_cast<double>(materialArea);
    for (auto& edge : index.edges_) {
        if (reverse[edge.ring_]) {
            std::swap(edge.a_, edge.b_);
        }
    }
    // A through-hole crosses the same connected surface twice. Air within distinct
    // nested closed shells cannot reach the exterior without crossing model material.
    if (std::any_of(
            layer.contours_.begin(),
            layer.contours_.end(),
            [&](const Contour& ring) { return ring.shell_ != layer.contours_.front().shell_; }) &&
        std::any_of(layer.contours_.begin(), layer.contours_.end(), [](const Contour& ring) {
            return ring.hole_;
        })) {
        const RingIndex          rings(layer.contours_);
        std::vector<std::size_t> parents(layer.contours_.size());
        for (std::size_t i = 0; i < parents.size(); ++i) {
            parents[i] = rings.FindContaining(layer.contours_[i].points_.front(), i);
        }
        for (std::size_t i = 0; i < parents.size(); ++i) {
            if (!layer.contours_[i].hole_) {
                continue;
            }
            std::set<std::uint32_t> inside;
            for (auto j = i; j != kNoContour; j = parents[j]) {
                const auto shell = layer.contours_[j].shell_;
                if (!inside.erase(shell)) {
                    inside.insert(shell);
                }
            }
            layer.contours_[i].sealed_void_ = !inside.empty();
        }
    }
    return {};
}

}
