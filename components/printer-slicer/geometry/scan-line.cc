/**
 * @file
 * @brief Clips lines against planar boundaries using half-open edges and exact capsules.
 */

#include "scan-line.h"

#include <algorithm>
#include <cmath>

namespace XOS::PrinterSlicer::Detail {

namespace {

/**
 * @brief Projects an axis-aligned box onto an axis.
 * @param box Local XY bounds.
 * @param axis Projection direction.
 * @return Minimum and maximum dot product over the box.
 */
glm::dvec2 Project(const Bounds& box, glm::dvec2 axis) noexcept {
    const glm::dvec2 start{box[axis.x < 0].x, box[axis.y < 0].y};
    const glm::dvec2 end{box[axis.x >= 0].x, box[axis.y >= 0].y};
    return {glm::dot(start, axis), glm::dot(end, axis)};
}

/**
 * @brief Intersects a line interval with one slab in the edge frame.
 * @param slab Minimum and maximum signed coordinates.
 * @param position Coordinate at line parameter zero.
 * @param velocity Coordinate derivative along the line.
 * @param range Line interval to trim.
 * @return True when a nonempty interval survives.
 */
bool ClipSlab(glm::dvec2 slab, double position, double velocity, glm::dvec2& range) {
    if (std::abs(velocity) < 1e-15) {
        return position >= slab.x && position <= slab.y;
    }
    const double a = (slab.x - position) / velocity;
    const double b = (slab.y - position) / velocity;
    range.x        = std::max(range.x, std::min(a, b));
    range.y        = std::min(range.y, std::max(a, b));
    return range.y > range.x;
}

/**
 * @brief Adds the portion of a line inside a disk.
 * @param position Disk center relative to the line origin.
 * @param direction Unit direction along the line.
 * @param domain Finite line interval.
 * @param radius Disk radius in millimeters.
 * @param result Destination for a nonempty chord.
 */
void AddDisk(
    glm::dvec2 position,
    glm::dvec2 direction,
    glm::dvec2 domain,
    double     radius,
    Intervals& result) {
    const double offset = std::abs(Cross(direction, position));
    if (offset >= radius) {
        return;
    }
    const double     half   = std::sqrt((radius - offset) * (radius + offset));
    const double     center = glm::dot(position, direction);
    const glm::dvec2 chord{std::max(domain.x, center - half), std::min(domain.y, center + half)};
    if (chord.x < chord.y) {
        result.push_back(chord);
    }
}

}

/**
 * @brief Intersects one rounded deposition segment with a finite line.
 * @param a Initial endpoint relative to the scan origin.
 * @param b Final endpoint relative to the scan origin.
 * @param direction Unit scan direction.
 * @param domain Finite extent along the scan.
 * @param radius Half width of the capsule.
 * @param result Receives the intersecting portions.
 */
void AppendCapsuleIntervals(
    glm::dvec2 a,
    glm::dvec2 b,
    glm::dvec2 direction,
    glm::dvec2 domain,
    double     radius,
    Intervals& result) {
    const auto   along  = b - a;
    const double length = glm::length(along);
    if (length > 0.0) {
        const auto axis   = along / length;
        const auto across = Left(axis);
        auto       strip  = domain;
        if (ClipSlab({0.0, length}, -glm::dot(a, axis), glm::dot(direction, axis), strip) &&
            ClipSlab({-radius, radius}, -glm::dot(a, across), glm::dot(direction, across), strip)) {
            result.push_back(strip);
        }
        AddDisk(b, direction, domain, radius, result);
    }
    AddDisk(a, direction, domain, radius, result);
}

/**
 * @brief Walks two ordered interval lists to find their common portions.
 * @param a First list.
 * @param b Second list.
 * @return The intersection.
 */
Intervals Intersect(const Intervals& a, const Intervals& b) {
    Intervals out;
    for (std::size_t i = 0, j = 0; i < a.size() && j < b.size();) {
        const glm::dvec2 range{std::max(a[i].x, b[j].x), std::min(a[i].y, b[j].y)};
        if (range.x < range.y) {
            out.push_back(range);
        }
        if (a[i].y < b[j].y) {
            ++i;
        } else {
            ++j;
        }
    }
    return out;
}

/**
 * @brief Removes covered portions without revisiting earlier ranges.
 * @param a Original intervals.
 * @param b Coverage to remove.
 * @return Remaining intervals.
 */
Intervals Subtract(const Intervals& a, const Intervals& b) {
    Intervals   out;
    std::size_t j = 0;
    for (auto range : a) {
        for (; j < b.size() && b[j].x < range.y; ++j) {
            if (b[j].y <= range.x) {
                continue;
            }
            if (range.x < b[j].x) {
                out.emplace_back(range.x, b[j].x);
            }
            range.x = b[j].y;
            if (range.x >= range.y) {
                break;
            }
        }
        if (range.x < range.y) {
            out.push_back(range);
        }
    }
    return out;
}

/**
 * @brief Collects ordered line intersections and pairs them with the even-odd rule.
 * @param index Indexed boundaries.
 * @param origin Beginning of the line's coordinate frame.
 * @param direction Unit direction along the scan.
 * @return Interior intervals.
 */
Intervals ScanInside(const EdgeIndex& index, glm::dvec2 origin, glm::dvec2 direction) {
    std::vector<double> crossings;
    const auto          normal   = Left(direction);
    const double        position = glm::dot(normal, origin);
    VisitEdges(
        index,
        [&](const Bounds& box) {
            const auto projection = Project(box, normal);
            return projection.x <= position + 1e-9 && projection.y >= position - 1e-9;
        },
        [&](const Edge& edge) {
            const double a = glm::dot(normal, edge.a_) - position;
            const double b = glm::dot(normal, edge.b_) - position;
            if ((a > 0.0) != (b > 0.0)) {
                const auto point = edge.a_ + (edge.b_ - edge.a_) * (a / (a - b));
                crossings.push_back(glm::dot(direction, point - origin));
            }
        });
    std::sort(crossings.begin(), crossings.end());
    Intervals out;
    for (std::size_t i = 1; i < crossings.size(); i += 2) {
        if (crossings[i] > crossings[i - 1]) {
            out.emplace_back(crossings[i - 1], crossings[i]);
        }
    }
    return out;
}

/**
 * @brief Projects and unions edge capsules intersected by a finite scanline.
 * @param index Indexed boundaries.
 * @param origin Local line origin.
 * @param direction Unit direction along the scan.
 * @param interval Finite line domain.
 * @param radius Capsule radius in millimeters.
 * @return Sorted capsule coverage.
 */
Intervals ScanCapsules(
    const EdgeIndex& index,
    glm::dvec2       origin,
    glm::dvec2       direction,
    glm::dvec2       interval,
    double           radius) {
    Intervals out;
    if (radius <= 0.0) {
        return out;
    }
    const auto   normal = Left(direction);
    const double offset = glm::dot(normal, origin);
    const double start  = glm::dot(direction, origin);
    VisitEdges(
        index,
        [&](const Bounds& box) {
            const auto across = Project(box, normal);
            if (across.x > offset + radius || across.y < offset - radius) {
                return false;
            }
            const auto along = Project(box, direction);
            return along.x <= start + interval.y + radius && along.y >= start + interval.x - radius;
        },
        [&](const Edge& edge) {
            AppendCapsuleIntervals(
                edge.a_ - origin, edge.b_ - origin, direction, interval, radius, out);
        });

    std::sort(out.begin(), out.end(), [](glm::dvec2 a, glm::dvec2 b) { return a.x < b.x; });
    std::size_t count = 0;
    for (const auto range : out) {
        if (count != 0 && range.x <= out[count - 1].y) {
            out[count - 1].y = std::max(out[count - 1].y, range.y);
        } else {
            out[count++] = range;
        }
    }
    out.resize(count);
    return out;
}

/**
 * @brief Subtracts boundary clearance from interior scan intervals.
 * @param index Indexed boundaries.
 * @param origin Local line origin.
 * @param direction Unit direction along the scan.
 * @param radius Erosion distance.
 * @return Interior portions at least radius from the boundary.
 */
Intervals
ScanEroded(const EdgeIndex& index, glm::dvec2 origin, glm::dvec2 direction, double radius) {
    auto inside = ScanInside(index, origin, direction);
    if (inside.empty() || radius <= 0.0) {
        return inside;
    }
    const auto excluded =
        ScanCapsules(index, origin, direction, {inside.front().x, inside.back().y}, radius);
    return Subtract(inside, excluded);
}

}
