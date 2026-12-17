/**
 * @file subdivision-report.h
 * @brief Explains a discarded refinement without leaking handles to a temporary mesh.
 */

#ifndef TS_SURFACE_OPERATOR_FACE_SUBDIVISION_REPORT_H
#define TS_SURFACE_OPERATOR_FACE_SUBDIVISION_REPORT_H

#include <cstddef>

namespace XOS::TS::Surface::FaceOps {

/**
 * @brief Reason a preview or edit could not be published.
 */
enum class SubdivisionError {
    /**
     * @brief All requested levels were accepted.
     */
    NONE,

    /**
     * @brief Level count or boundary mode is invalid.
     */
    OPTIONS,

    /**
     * @brief A crease value or an attribute type is invalid.
     */
    ATTRIBUTE,

    /**
     * @brief An explicit or stored texture domain is incomplete or nonfinite.
     */
    UV,

    /**
     * @brief Expected output exceeds the face budget or handle capacity.
     */
    CAPACITY,

    /**
     * @brief The source or a child failed the topology, geometric or closure checks.
     */
    GEOMETRY
};

/**
 * @brief Describes a failed request without exposing any unpublished version.
 */
struct SubdivisionReport {
    /**
     * @brief Outcome of the most recent call.
     */
    SubdivisionError error_ = SubdivisionError::NONE;

    /**
     * @brief Zero for input errors or success, otherwise the first failed child level.
     */
    int level_ = 0;

    /**
     * @brief Number of polygons that could not be triangulated reliably at that level.
     */
    size_t unresolved_faces_ = 0;

    /**
     * @brief Number of detected contact groups, even when coverage is incomplete.
     */
    size_t intersections_ = 0;

    /**
     * @brief Number of successful levels requiring local fold prevention.
     */
    size_t adjusted_levels_ = 0;

    /**
     * @brief Number of changed samples summed over those levels.
     */
    size_t adjusted_vertices_ = 0;

    /**
     * @brief Largest local retreat from a raw stencil, measured in model units.
     */
    double max_displacement_ = 0;
};

}

#endif
