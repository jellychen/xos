/**
 * @file merge-history.h
 * @brief Records one-operand provenance after planar face regularization.
 */

#ifndef TS_SOLID_HELD_MERGE_HISTORY_H
#define TS_SOLID_HELD_MERGE_HISTORY_H

#include <cstdint>
#include <vector>

namespace XOS::TS::Solid {

/**
 * @brief Maps each source id to its destination, allowing many sources per result.
 */
struct MergeHistory {
    /**
     * @brief Marker for a dissolved edge or a vertex removed during regularization.
     */
    static constexpr std::uint32_t removed_ = UINT32_MAX;

    /**
     * @brief Source face, edge and vertex ids index their corresponding array.
     * Collinear segments joined at a removed vertex share one destination edge id.
     */
    std::vector<std::uint32_t> faces_, edges_, vertices_;
};

}

#endif
