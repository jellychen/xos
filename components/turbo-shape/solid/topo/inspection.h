/**
 * @file inspection.h
 * @brief Defines levels and findings for precise planar body checks.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_TOPO_INSPECTION_H
#define TS_SOLID_TOPO_INSPECTION_H

#include <cstdint>
#include <optional>
#include <vector>

namespace XOS::TS::Solid {

/**
 * @brief Successive inspection levels matching SolidCore's topology and geometry scopes.
 */
enum class CheckLevel {
    /**
     * @brief Oriented incidence, connected fans and a single closed shell.
     */
    BASIC,
    /**
     * @brief Adds edge lengths, support geometry and trim agreement.
     */
    GEOMETRY,
    /**
     * @brief Also rebuilds and checks the complete shell for intersections and orientation.
     */
    ALL
};

/**
 * @brief Outcome of a boundary inspection.
 */
enum class CheckStatus {
    /**
     * @brief Invalid numerical limits or unknown check level.
     */
    INVALID_REQUEST,
    /**
     * @brief Broken incidence, missing elements, repeated corners or disconnected shells.
     */
    TOPOLOGY,
    /**
     * @brief Nonfinite coordinates, degenerate support or zero edge length.
     */
    GEOMETRY,
    /**
     * @brief Spatial edge samples disagree or the fitted trim exceeds the requested budget.
     */
    GAP,
    /**
     * @brief The shell failed a full trim, orientation, intersection or precision check.
     */
    INVALID_SHELL,
    /**
     * @brief All requested checks passed.
     */
    SUCCESS
};

/**
 * @brief Measured edge lengths and the largest distance between a trim and its 3D edge.
 * @details Indices refer to the exact input snapshot. Short but nonzero edges are warnings.
 */
struct Inspection {
    /**
     * @brief Result at the requested level. Failed checks can still have useful diagnostics.
     */
    CheckStatus status_ = CheckStatus::INVALID_REQUEST;

    /**
     * @brief Shortest edge index, length and all edges shorter than the supplied threshold.
     */
    std::optional<std::uint32_t> shortest_edge_;
    double                       minimum_length_ = 0.;
    std::vector<std::uint32_t>   short_edges_;

    /**
     * @brief Largest endpoint or midpoint residual, its directed use, and fraction along that use.
     * No use is selected for the basic level.
     */
    double                       largest_gap_ = 0., fraction_ = 0.;
    std::optional<std::uint32_t> worst_use_;

    /**
     * @brief Tests whether every requested check passed.
     * @return True even when advisory short edges are present.
     */
    [[nodiscard]] explicit operator bool() const noexcept {
        return status_ == CheckStatus::SUCCESS;
    }
};

}

#endif
