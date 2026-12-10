/**
 * @file
 * @brief Defines the vertical extent and topology of one checked face.
 */

#ifndef PRINTER_SLICER_MESH_INDEXED_FACE_H
#define PRINTER_SLICER_MESH_INDEXED_FACE_H

#include <array>
#include <cstdint>

namespace XOS::PrinterSlicer::Detail {

/**
 * @brief Stores the information needed to query and intersect a triangle.
 */
struct IndexedFace {
    /**
     * @brief Three canonical, unoriented edge IDs.
     */
    std::array<std::uint32_t, 3> edges_;
    /**
     * @brief Lowest vertex height above the bed.
     */
    double low_;
    /**
     * @brief Highest vertex height above the bed.
     */
    double high_;
    /**
     * @brief Absolute vertical component of the triangle's unit normal.
     */
    double slope_;
    /**
     * @brief Edge-connected surface component used to distinguish tunnels from sealed voids.
     */
    std::uint32_t shell_ = 0;
};

}

#endif
