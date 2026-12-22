/**
 * @file options.h
 * @brief Bounds local edits during repair of indexed polygons.
 */

#ifndef TS_SOUP_DOCTOR_OPTIONS_H
#define TS_SOUP_DOCTOR_OPTIONS_H

#include "base/math/vector.h"

#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>

namespace XOS::TS::SoupDoctor {

/**
 * @brief Local repair limits in the coordinate system of the input Soup.
 */
struct Options {
    /**
     * @brief Scale-dependent edge and altitude threshold relative to each connected part diagonal.
     */
    double relative_tolerance_ = 1.e-7;

    /**
     * @brief Absolute edge and altitude floor in model units.
     */
    double minimum_length_ = 0.;

    /**
     * @brief Absolute polygon area floor in squared model units.
     */
    double minimum_area_ = 0.;

    /**
     * @brief Maximum seam distance in model units. Zero uses four length tolerances.
     */
    double stitch_distance_ = 0.;

    /**
     * @brief Maximum sides per new cap, zero allows any simple boundary.
     */
    size_t max_hole_edges_ = 0;

    /**
     * @brief Maximum displacement for separating otherwise touching vertex fans.
     * Zero disables clearance. A negative value first tries four effective length tolerances.
     * At coarse float spacing it also permits narrow incident strips with motion limited to
     * 0.1 percent of the shortest incident edge and the specified deviation budget.
     */
    double contact_clearance_ = -1.;

    /**
     * @brief Original polygons whose ordered corner positions and UVs must remain unchanged.
     * The caller retains storage for the duration of Repair.
     */
    std::span<const uint32_t> protected_faces_;

    /**
     * @brief Maximum number of original polygons that may be modified or removed.
     */
    size_t max_changed_faces_ = std::numeric_limits<size_t>::max();

    /**
     * @brief Optional two-way surface distance budget, including filled holes and buried patches.
     * Infinity disables the additional geometric envelope check.
     */
    double max_deviation_ = std::numeric_limits<double>::infinity();

    /**
     * @brief Fraction of an incident edge available for automatic contact clearance.
     * A zero limit locks all surviving corners. Explicit absolute budgets still apply.
     */
    double max_local_motion_ = .001;

    /**
     * @brief Refuse inferred hole fills and excisions when missing shape cannot be certified.
     * Disable for automatic closure. Consult RepairDetails::inferred_surface_ after each run.
     */
    bool require_measured_surface_ = false;

    /**
     * @brief Original faces identifying positive solids among intersecting siblings.
     * Supply one face per shell. Storage is borrowed through Pipeline::Run.
     */
    std::span<const uint32_t> solid_faces_;

    /**
     * @brief Original faces identifying subtractive walls among intersecting siblings.
     * Supply one face per shell. Storage is borrowed through Pipeline::Run.
     */
    std::span<const uint32_t> cavity_faces_;

    /**
     * @brief Allow relative input winding to classify unmarked crossing siblings.
     * Leave disabled for files with unknown or inconsistent orientation.
     */
    bool trust_shell_winding_ = false;

    /**
     * @brief Required Euler characteristic of the complete closed result, if known.
     */
    std::optional<int64_t> expected_euler_;

    /**
     * @brief Required number of connected boundary shells, counting cavity walls separately.
     */
    std::optional<size_t> expected_shells_;

    /**
     * @brief Off-surface points that must remain inside solid material.
     * Positions in model space are borrowed through Pipeline::Run.
     */
    std::span<const glm::dvec3> solid_samples_;

    /**
     * @brief Off-surface points that must remain empty, e.g. along a designed bore.
     * Positions in model space are borrowed through Pipeline::Run.
     */
    std::span<const glm::dvec3> void_samples_;
};

}

#endif
