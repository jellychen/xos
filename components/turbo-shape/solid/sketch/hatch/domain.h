/**
 * @file domain.h
 * @brief Retains a validated hatch boundary and per-family projections.
 * @details C++20 adaptation of SolidCore planar hatching. See solid/NOTICE.
 */

#ifndef TS_SOLID_SKETCH_HATCH_DOMAIN_H
#define TS_SOLID_SKETCH_HATCH_DOMAIN_H

#include "event.h"
#include "frame.h"

#include <array>
#include <span>
#include <vector>

namespace XOS::TS::Solid::Detail::Hatch {

/**
 * @brief One corner projected once per family and classified once per line.
 */
struct Projection {
    /**
     * @brief Cached tangent and normal projections, then relative height and side.
     */
    Bound along_, height_, relative_;
    int   side_;
};

/**
 * @brief Validated boundary and reusable contact buffers for all members of a hatch.
 */
class Domain {
public:

    /**
     * @brief Checks supported region layouts and rejects uncertain topology.
     * @param region Borrowed profile for the duration of construction.
     * @param budget Shared work allowance.
     * @throws Refusal On unsupported or invalid boundaries.
     */
    Domain(const ProfileRegion& region, Budget& budget);

    /**
     * @brief Projects corners once per family, or bounds a circular region analytically.
     * @param frame Validated drawing frame.
     * @param budget Shared work allowance.
     * @return Lowest and highest possible normal coordinates.
     * @throws Refusal If the bounds are unresolved.
     */
    [[nodiscard]] std::pair<double, double> Prepare(const Frame& frame, Budget& budget);

    /**
     * @brief Finds the material windows on a member.
     * @param frame Current family frame.
     * @param offset Exact enclosure of the member offset.
     * @param budget Shared work allowance.
     * @return Span valid until the next clip.
     * @throws Refusal On uncertainty or resource limits.
     */
    [[nodiscard]] std::span<const Window> Clip(const Frame& frame, Bound offset, Budget& budget);

private:

    /**
     * @brief Packed polygon corners, exclusive loop ends and cached projections in the same order.
     */
    std::vector<glm::dvec2>  corners_;
    std::vector<std::size_t> ends_;
    std::vector<Projection>  projected_;

    /**
     * @brief Canonical outer and inner circles. Zero count selects polygon processing.
     */
    std::array<CircularArc, 2> circles_{};
    std::size_t                circle_count_ = 0;

    /**
     * @brief Member scratch storage retained across line and family changes.
     */
    std::vector<Event>  events_;
    std::vector<Window> windows_;

    /**
     * @brief Appends an event with both event and work charges.
     * @param event Single contact on the current member.
     * @param budget Remaining allowances.
     * @throws Refusal If a counter is exhausted.
     */
    void Record(const Event& event, Budget& budget);

    /**
     * @brief Generates oriented crossings, contacts and coincident intervals.
     * @param offset Member height enclosure.
     * @param budget Remaining allowances.
     * @throws Refusal When a side or an end cannot be resolved.
     */
    void PolygonEvents(Bound offset, Budget& budget);

    /**
     * @brief Generates analytic contacts for a disk or concentric annulus.
     * @param frame Current family frame.
     * @param offset Member height enclosure.
     * @param budget Remaining allowances.
     * @throws Refusal When tangency cannot be decided.
     */
    void CircleEvents(const Frame& frame, Bound offset, Budget& budget);
};

}

#endif
