/**
 * @file mesh.h
 * @brief Defines the shared-index triangle surface returned by font extrusion.
 */

#ifndef XOS_FONT_MESH_H
#define XOS_FONT_MESH_H

#include <array>
#include <vector>

namespace XOS::Font {

/**
 * @brief Owns a positive-Z planar fill or an outward-oriented solid with shared seams.
 */
struct Mesh {
    /**
     * @brief Accepted planar opening radius in model units.
     */
    double corner_radius_ = 0.0;

    /**
     * @brief Accepted vertical depth of each rim. The local inset can be smaller.
     */
    double rim_depth_ = 0.0;

    /**
     * @brief Effective number of chords on each rim, zero for a square or flat surface.
     */
    unsigned rim_segments_ = 0;

    /**
     * @brief Model-space positions centered in depth about Z = 0.
     */
    std::vector<std::array<double, 3>> positions_;

    /**
     * @brief Zero-based vertex triples, counterclockwise when seen from outside.
     */
    std::vector<std::array<unsigned, 3>> triangles_;
};

}

#endif
