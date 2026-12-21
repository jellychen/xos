/**
 * @file counts.h
 * @brief Summarizes the exact topological elements in one body.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_TOPO_COUNTS_H
#define TS_SOLID_TOPO_COUNTS_H

#include <cstddef>

namespace XOS::TS::Solid {

/**
 * @brief Counts in the immutable boundary, excluding triangulation diagonals and UV seams.
 */
struct TopologyCounts {
    /**
     * @brief Trimmed faces, unique shared edges and spatial vertices.
     */
    std::size_t faces_ = 0, edges_ = 0, vertices_ = 0;
};

}

#endif
