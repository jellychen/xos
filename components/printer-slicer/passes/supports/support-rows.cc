/**
 * @file
 * @brief Aligns support sampling with regional boundaries and preserves sub-pitch overhangs.
 */

#include "support-rows.h"

#include <algorithm>
#include <cmath>

namespace XOS::PrinterSlicer::Detail {

namespace {

/**
 * @brief Collects transverse extrema of rings intersecting the island's world-aligned bounds.
 * @param section Local boundary hierarchy.
 * @param layer Ring owners in input coordinates.
 * @param origin Coordinate translation.
 * @param box Bounds of the current island in local XY.
 * @param range Transverse interval of the island.
 * @param normal Unit transverse direction.
 * @param lateral Additional transverse offset around lower boundary extrema.
 * @param cuts Output band boundaries.
 */
void AddSweepEvents(
    const EdgeIndex&     section,
    const Layer&         layer,
    glm::dvec2           origin,
    const Bounds&        box,
    glm::dvec2           range,
    glm::dvec2           normal,
    double               lateral,
    std::vector<double>& cuts) {
    std::vector<bool> visited(layer.contours_.size());
    VisitEdges(
        section,
        [&](const Bounds& bounds) {
            return glm::all(glm::lessThanEqual(box[0], bounds[1])) &&
                   glm::all(glm::lessThanEqual(bounds[0], box[1]));
        },
        [&](const Edge& edge) {
            if (visited[edge.ring_]) {
                return;
            }
            visited[edge.ring_] = true;
            const auto& ring    = layer.contours_[edge.ring_].points_;
            for (std::size_t i = 0; i < ring.size(); ++i) {
                const auto   point  = ring[i] - origin;
                const double height = glm::dot(point, normal);
                if (height <= range.x + 1e-8 || height >= range.y - 1e-8 ||
                    glm::any(glm::lessThan(point, box[0])) ||
                    glm::any(glm::greaterThan(point, box[1]))) {
                    continue;
                }
                const double before =
                    glm::dot(ring[(i + ring.size() - 1) % ring.size()] - ring[i], normal);
                const double after = glm::dot(ring[(i + 1) % ring.size()] - ring[i], normal);
                if (std::min(before, after) >= -1e-9 || std::max(before, after) <= 1e-9) {
                    for (const double cut : {height, height - lateral, height + lateral}) {
                        if (cut > range.x + 1e-8 && cut < range.y - 1e-8) {
                            cuts.push_back(cut);
                        }
                    }
                }
            }
        });
}

}

/**
 * @brief Uses the principal axis of the length-weighted edge tangent tensor.
 * @param contour Nonempty outer loop.
 * @return Canonical normalized tangent, with a longest-edge fallback for isotropic loops.
 */
glm::dvec2 SupportRowDirection(const Contour& contour) noexcept {
    glm::dvec2  moment(0.0), longest(1.0, 0.0);
    double      perimeter = 0.0, maximum = 0.0;
    const auto& ring = contour.points_;
    for (std::size_t i = 0; i < ring.size(); ++i) {
        const auto   d      = ring[(i + 1) % ring.size()] - ring[i];
        const double length = glm::length(d);
        if (length <= 0.0) {
            continue;
        }
        moment += glm::dvec2(d.x * d.x - d.y * d.y, 2.0 * d.x * d.y) / length;
        perimeter += length;
        if (length > maximum) {
            maximum = length;
            longest = d / length;
        }
    }
    auto direction = longest;
    if (glm::length(moment) > 1e-8 * perimeter) {
        const double angle = 0.5 * std::atan2(moment.y, moment.x);
        direction          = {std::cos(angle), std::sin(angle)};
    }
    if (std::abs(direction.x) < 1e-12) {
        return {0, 1};
    }
    if (std::abs(direction.y) < 1e-12) {
        return {1, 0};
    }
    return direction.x < 0.0 ? -direction : direction;
}

/**
 * @brief Places at least one sample row inside each nondegenerate sweep band.
 * @param current Upper model layer.
 * @param lower Adjacent lower model layer.
 * @param section Upper local edge hierarchy.
 * @param previous Lower local edge hierarchy.
 * @param island Upper outer contour.
 * @param origin Translation to input XY.
 * @param normal Unit transverse direction.
 * @param spacing Maximum row spacing.
 * @param lateral Overhang allowance to sample at the previous boundary extrema.
 * @return Local row offsets, or no value on resource exhaustion.
 */
std::optional<std::vector<double>> SupportRowOffsets(
    const Layer&     current,
    const Layer&     lower,
    const EdgeIndex& section,
    const EdgeIndex& previous,
    std::size_t      island,
    glm::dvec2       origin,
    glm::dvec2       normal,
    double           spacing,
    double           lateral) {
    const auto& ring  = current.contours_[island].points_;
    const auto  first = ring.front() - origin;
    Bounds      box{first, first};
    glm::dvec2  range(glm::dot(first, normal));
    for (const auto point : ring) {
        const auto local    = point - origin;
        box[0]              = glm::min(box[0], local);
        box[1]              = glm::max(box[1], local);
        const double height = glm::dot(local, normal);
        range.x             = std::min(range.x, height);
        range.y             = std::max(range.y, height);
    }
    std::vector<double> cuts{range.x, range.y};
    AddSweepEvents(section, current, origin, box, range, normal, 0.0, cuts);
    AddSweepEvents(previous, lower, origin, box, range, normal, lateral, cuts);
    std::ranges::sort(cuts);
    std::vector<double> rows;
    for (std::size_t band = 1; band < cuts.size(); ++band) {
        const double extent = cuts[band] - cuts[band - 1];
        if (extent < 1e-8) {
            continue;
        }
        const double subdivisions = std::max(1.0, std::ceil(extent / spacing - 1e-12));
        if (subdivisions > static_cast<double>(100000 - rows.size())) {
            return std::nullopt;
        }
        const auto count = static_cast<std::size_t>(subdivisions);
        for (std::size_t row = 0; row < count; ++row) {
            rows.push_back(std::lerp(cuts[band - 1], cuts[band], (row + 0.5) / count));
        }
    }
    return rows;
}

}
