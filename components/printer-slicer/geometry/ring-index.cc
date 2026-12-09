/**
 * @file
 * @brief Implements indexed point-in-ring and nested island lookup.
 */

#include "ring-index.h"

#include "ring-area.h"

#include <algorithm>
#include <cmath>

namespace XOS::PrinterSlicer::Detail {

namespace {

/**
 * @brief Tests whether a point can lie inside a ring or subtree bounding box.
 * @param box Minimum and maximum corners.
 * @param point Input XY point.
 * @return True for coordinates inside or on the box.
 */
bool InBox(const Bounds& box, glm::dvec2 point) noexcept {
    return glm::all(glm::lessThanEqual(box[0], point)) &&
           glm::all(glm::lessThanEqual(point, box[1]));
}

/**
 * @brief Evaluates the half-open ray parity rule against a simple ring.
 * @param ring Source ring vertices in input coordinates.
 * @param point Query point away from its boundary.
 * @return True when the ring encloses the point.
 */
bool InRing(const std::vector<glm::dvec2>& ring, glm::dvec2 point) noexcept {
    bool inside = false;
    auto a      = ring.back();
    for (const auto b : ring) {
        if ((a.y > point.y) != (b.y > point.y)) {
            const double t = (point.y - a.y) / (b.y - a.y);
            inside ^= std::lerp(a.x, b.x, t) > point.x;
        }
        a = b;
    }
    return inside;
}

}

/**
 * @brief Indexes each valid source ring and its enclosing bounds.
 * @param rings Borrowed section contours.
 * @throws std::bad_alloc If indexing storage cannot be allocated.
 */
RingIndex::RingIndex(std::span<const Contour> rings) : rings_(rings) {
    items_.reserve(rings.size());
    for (std::size_t i = 0; i < rings.size(); ++i) {
        const auto& points = rings[i].points_;
        if (points.size() < 3) {
            return;
        }
        auto low  = points.front();
        auto high = low;
        for (const auto point : points) {
            if (!std::isfinite(point.x) || !std::isfinite(point.y) || std::abs(point.x) > 1e6 ||
                std::abs(point.y) > 1e6) {
                return;
            }
            low  = glm::min(low, point);
            high = glm::max(high, point);
        }
        const long double area = std::abs(TwiceRingArea(points));
        if (area == 0) {
            return;
        }
        items_.push_back({
            i, {low, high},
             area
        });
    }
    if (items_.size() > 8) {
        boxes_.resize(items_.size() + 2);
        Build(0, items_.size(), 1);
    }
}

/**
 * @brief Detects whether indexing stopped on an invalid ring.
 * @return True if every contour has an index item.
 */
bool RingIndex::IsValid() const noexcept {
    return items_.size() == rings_.size();
}

/**
 * @brief Partitions contour boxes by the widest axis for point queries.
 * @param first First item in the node.
 * @param last Exclusive end of the node.
 * @param node Bounds index.
 */
void RingIndex::Build(std::size_t first, std::size_t last, std::size_t node) {
    auto bounds = items_[first].box_;
    for (std::size_t i = first + 1; i < last; ++i) {
        bounds[0] = glm::min(bounds[0], items_[i].box_[0]);
        bounds[1] = glm::max(bounds[1], items_[i].box_[1]);
    }
    boxes_[node] = bounds;
    if (last - first <= 8) {
        return;
    }

    const auto extent = bounds[1] - bounds[0];
    const int  axis   = extent.x >= extent.y ? 0 : 1;
    const auto middle = first + (last - first) / 2;
    const auto begin  = items_.begin();
    std::nth_element(
        begin + first, begin + middle, begin + last, [axis](const Item& a, const Item& b) {
            return a.box_[0][axis] + a.box_[1][axis] < b.box_[0][axis] + b.box_[1][axis];
        });
    Build(first, middle, node * 2);
    Build(middle, last, node * 2 + 1);
}

/**
 * @brief Searches only bounding boxes which can enclose a query point.
 * @param point Input query coordinates.
 * @param ignored Contour omitted from the query.
 * @param first First item in the node.
 * @param last Exclusive end of the node.
 * @param node Bounds index.
 * @param best Smallest containing ring so far.
 */
void RingIndex::Find(
    glm::dvec2   point,
    std::size_t  ignored,
    std::size_t  first,
    std::size_t  last,
    std::size_t  node,
    const Item*& best) const noexcept {
    if (!boxes_.empty() && !InBox(boxes_[node], point)) {
        return;
    }
    if (last - first > 8) {
        const auto middle = first + (last - first) / 2;
        Find(point, ignored, first, middle, node * 2, best);
        Find(point, ignored, middle, last, node * 2 + 1, best);
        return;
    }

    // Disjoint boundaries are either separate or nested, so area selects the deepest ring.
    for (std::size_t i = first; i < last; ++i) {
        const auto& item = items_[i];
        if (item.ring_ != ignored && (best == nullptr || item.area_ < best->area_) &&
            InBox(item.box_, point) && InRing(rings_[item.ring_].points_, point)) {
            best = &item;
        }
    }
}

/**
 * @brief Selects the innermost contour enclosing a point.
 * @param point Input XY point.
 * @param ignored Contour omitted from the search.
 * @return Index into the original array, or kNoContour.
 */
std::size_t RingIndex::FindContaining(glm::dvec2 point, std::size_t ignored) const noexcept {
    const Item* best = nullptr;
    if (IsValid()) {
        Find(point, ignored, 0, items_.size(), 1, best);
    }
    return best == nullptr ? kNoContour : best->ring_;
}

/**
 * @brief Selects a point's material island according to the deepest ring's type.
 * @param point Input XY point.
 * @return Exterior ring index, or kNoContour outside material.
 */
std::size_t RingIndex::FindIsland(glm::dvec2 point) const noexcept {
    const auto ring = FindContaining(point);
    return ring != kNoContour && !rings_[ring].hole_ ? ring : kNoContour;
}

}
