/**
 * @file analysis.h
 * @brief Groups source diagnostics for interactive repair.
 */

#ifndef TS_SOUP_DOCTOR_ASSIST_ANALYSIS_H
#define TS_SOUP_DOCTOR_ASSIST_ANALYSIS_H

#include "region.h"
#include "soup/doctor/doctor.h"

namespace XOS::TS::SoupDoctor {

/**
 * @brief Immutable selection index built once per inspected revision.
 */
struct Analysis {
    /**
     * @brief Full source audit including unresolvable input defects.
     */
    Report report_;

    /**
     * @brief Defects grouped by category and connectivity.
     */
    std::vector<Region> regions_;

    /**
     * @brief Simple boundary cycles in source vertex numbers, without repeated endpoints.
     */
    std::vector<std::vector<uint32_t>> boundaries_;

    /**
     * @brief Connected face sets joined across edges with exactly two uses.
     */
    std::vector<std::vector<uint32_t>> shells_;

    /**
     * @brief Maps an input face to its connected face set, empty on malformed input.
     */
    std::vector<uint32_t> shell_ids_;

    /**
     * @brief Builds a read-only overlay without touching the mesh.
     * @param source Original model, required only during construction.
     */
    explicit Analysis(const Soup& source);

    /**
     * @brief Tests an undirected side in the original, unmodified polygon rings.
     * @param a First source vertex.
     * @param b Second source vertex.
     * @return True for a measured side between distinct indices in this revision.
     */
    [[nodiscard]] bool HasEdge(uint32_t a, uint32_t b) const noexcept;

private:

    /**
     * @brief Start of each lower endpoint's neighbor range, with a final sentinel.
     */
    std::vector<uint32_t> edge_starts_;

    /**
     * @brief Distinct higher endpoints in ascending order within each vertex range.
     */
    std::vector<uint32_t> edge_ends_;
};

}

#endif
