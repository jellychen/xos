/**
 * @file region.h
 * @brief Exposes selections in the numbering of the session input.
 */

#ifndef TS_SOUP_DOCTOR_ASSIST_REGION_H
#define TS_SOUP_DOCTOR_ASSIST_REGION_H

#include "soup/doctor/report.h"

namespace XOS::TS::SoupDoctor {

/**
 * @brief Identifies the diagnostic responsible for a selectable region.
 */
enum class Defect {
    /**
     * @brief Connected open sides, including ambiguous branched chains.
     */
    OPENING,
    /**
     * @brief An overused edge or a vertex shared by unrelated fans.
     */
    NON_MANIFOLD,
    /**
     * @brief One connected group of intersecting faces.
     */
    INTERSECTION,
    /**
     * @brief Short edges and collapsed faces.
     */
    DEGENERATE,
    /**
     * @brief Coincidences, repeated faces and unreferenced positions.
     */
    REDUNDANT,
    /**
     * @brief Conflicting winding or an unresolved face.
     */
    ORIENTATION
};

/**
 * @brief Input selections for highlighting a defect and its affected incident faces.
 */
struct Region {
    /**
     * @brief Diagnostic category for filtering and display.
     */
    Defect defect_ = Defect::OPENING;

    /**
     * @brief Input vertices to highlight.
     */
    std::vector<uint32_t> vertices_;

    /**
     * @brief Original undirected sides, stored with the lower endpoint first.
     */
    std::vector<Edge> edges_;

    /**
     * @brief Original polygon numbers before any correction.
     */
    std::vector<uint32_t> faces_;

    /**
     * @brief Index in Analysis::boundaries_ for a simple cycle, UINT32_MAX otherwise.
     */
    uint32_t boundary_ = UINT32_MAX;
};

}

#endif
