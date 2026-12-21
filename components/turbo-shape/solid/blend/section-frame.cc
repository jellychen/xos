/**
 * @file section-frame.cc
 * @brief Samples and orients the open sections of a blend.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "section-frame.h"

#include "solid/curve/plane-section.h"
#include "solid/nurbs/homogeneous.h"

namespace XOS::TS::Solid {

/**
 * @brief Samples a polyline at equal arc lengths without changing the supplied leaving vector.
 * @param points Ordered section points.
 * @param leave Direction into the blend.
 * @param stations Sample count from two through 257.
 * @return Station frames or no value for invalid or collapsed sections.
 */
std::optional<std::vector<BlendFrame>>
PointFrames(std::span<const glm::dvec3> points, glm::dvec3 leave, std::size_t stations) {
    if (stations < 2 || stations > 257 || points.size() < 2 || !Detail::Finite(leave)) {
        return {};
    }
    std::vector<double> lengths;
    lengths.reserve(points.size() - 1);
    double total = 0.;
    for (std::size_t i = 1; i < points.size(); ++i) {
        const double length = glm::distance(points[i - 1], points[i]);
        lengths.push_back(length);
        total += length;
    }
    if (!(total > 0. && std::isfinite(total))) {
        return {};
    }
    std::vector<BlendFrame> frames;
    frames.reserve(stations);
    frames.push_back({points.front(), leave});
    double      walked = 0.;
    std::size_t edge   = 0;
    for (std::size_t i = 1; i + 1 < stations; ++i) {
        const double want = total * static_cast<double>(i) / static_cast<double>(stations - 1);
        while (edge + 1 < lengths.size() && walked + lengths[edge] < want) {
            walked += lengths[edge++];
        }
        const double t =
            lengths[edge] > 0. ? std::clamp((want - walked) / lengths[edge], 0., 1.) : 0.;
        frames.push_back({points[edge] + (points[edge + 1] - points[edge]) * t, leave});
    }
    frames.push_back({points.back(), leave});
    return frames;
}

/**
 * @brief Chooses a consistent direction by matching endpoints of consecutive open sections.
 * @param ends Ordered endpoints per section.
 * @param error Optional reason for refusing the sequence.
 * @return One reversal flag per section, absent for closed or invalid input.
 */
std::optional<std::vector<bool>> OpenSectionTurns(
    std::span<const SpatialLine> ends,
    SectionRefusal*              error) {
    if (error) {
        *error = SectionRefusal::NONE;
    }
    std::vector<bool> result;
    result.reserve(ends.size());
    SpatialLine previous{};
    for (const auto& pair : ends) {
        const auto& [a, b] = pair;
        const double width = glm::distance(a, b);
        if (!std::isfinite(width) || width <= ZoneTolerance()) {
            if (error) {
                *error = std::isfinite(width) ? SectionRefusal::CLOSED : SectionRefusal::NOT_FINITE;
            }
            return {};
        }
        bool flip = false;
        if (!result.empty()) {
            const double direct   = glm::distance(a, previous[0]) + glm::distance(b, previous[1]);
            const double reversed = glm::distance(a, previous[1]) + glm::distance(b, previous[0]);
            if (!std::isfinite(direct) || !std::isfinite(reversed)) {
                if (error) {
                    *error = SectionRefusal::NOT_FINITE;
                }
                return {};
            }
            flip = direct > reversed;
        }
        previous = flip ? SpatialLine{b, a} : pair;
        result.push_back(flip);
    }
    return result;
}

}
